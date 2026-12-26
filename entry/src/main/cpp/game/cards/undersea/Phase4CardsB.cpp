#include "game/cards/undersea/Phase4CardsB.h"
#include "game/core/BattleEventBus.h"
#include "game/core/BattleWorld.h"
#include "game/core/BehaviorRegistry.h"
#include "game/systems/SpriteAnimSystem.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <string>
#include <unordered_map>
#include <unordered_set>
#include <vector>

// Phase 4 Slice-B cards (31 cards) and custom p4b_bullet_* projectiles.
// Ported 1:1 from FVM-Reborn GML (objects/obj_<id>/*) across evolution shapes 0/1/2.
// Strict C++17 -fno-exceptions compliance: exception-free, zero RTTI casts.

namespace fvm {

namespace SpriteAnimSystem {
std::string GetBattlePrevPlacedCardId(const BattleWorld& world);
} // namespace SpriteAnimSystem

namespace {

constexpr float kPi = 3.14159265358979323846f;
constexpr float kDegToRad = kPi / 180.0f;

bool StepCardStatusAndCheckCanAct(CardBase& c, BattleWorld& world) {
    const int savedOrigin = c.originCycle;
    const int savedCycle = c.cycle;
    const int savedAtkTimer = c.attackTimer;
    const CardState savedState = c.state;
    c.originCycle = 0;
    c.CardBase::OnStep(world);
    c.originCycle = savedOrigin;
    if (!c.alive) {
        c.cycle = savedCycle;
        return false;
    }
    if (c.state != CardState::Sleep && c.state != CardState::Awake &&
        savedState != CardState::Sleep && savedState != CardState::Awake) {
        c.state = savedState;
    }
    c.cycle = c.isSlowdown ? (savedOrigin * 2) : savedOrigin;
    c.attackTimer = savedAtkTimer;
    return !c.isFrozen && !c.isMedusaStatue &&
           c.state != CardState::Sleep && c.state != CardState::Awake;
}

// ---------------------------------------------------------------------------
// Shared helpers & zero-RTTI bullet spawn handoff
// ---------------------------------------------------------------------------

struct PendingBulletInit {
    bool active = false;
    int shape = 0;
    int startCol = 0;
    int targetCol = -1;
    int targetRow = -1;
    float vx = 8.0f;
    float vy = 0.0f;
    float targetX = 0.0f;
    float throwerY = 0.0f;
    EntityId targetEnemyId = kInvalidEntityId;
    bool rowRestricted = true;
};

PendingBulletInit g_pendingBullet{};

EntityId SpawnConfiguredBullet(BattleWorld& world, const std::string& bulletId,
                               float bx, float by, int row, float damage,
                               DamageType dmgType, const PendingBulletInit& cfg) {
    g_pendingBullet = cfg;
    g_pendingBullet.active = true;
    const EntityId id = world.SpawnBullet(bulletId, bx, by, row, damage, dmgType);
    g_pendingBullet.active = false;
    return id;
}

std::string ShapeSuffixSprite(const char* base, int shape, int maxShape = 2) {
    const int s = std::clamp(shape, 0, maxShape);
    if (s == 1) return std::string(base) + "_1";
    if (s >= 2) return std::string(base) + "_2";
    return std::string(base);
}

std::string TieredDamageSprite(const char* base, int shape, int maxShape, float hp, float maxHp) {
    const int s = std::clamp(shape, 0, maxShape);
    int tier = 0;
    if (maxHp > 0.0f) {
        if (hp <= 0.33f * maxHp) {
            tier = 2;
        } else if (hp <= 0.67f * maxHp) {
            tier = 1;
        }
    }
    return std::string(base) + "_" + std::to_string(s) + "_" + std::to_string(tier);
}

struct BombRect {
    float xRadius = 0.0f;
    int rowRadius = 0;
};

bool BombInBlast(const EnemyBase& e, float srcX, int srcRow,
                 const BombRect* rects, size_t count) {
    for (size_t i = 0; i < count; ++i) {
        if (std::fabs(e.x - srcX) < rects[i].xRadius &&
            std::abs(e.gridRow - srcRow) <= rects[i].rowRadius) {
            return true;
        }
    }
    return false;
}

bool BombInBlast(const EnemyBase& e, float srcX, int srcRow, float xRadius, int rowRadius) {
    return std::fabs(e.x - srcX) < xRadius &&
           std::abs(e.gridRow - srcRow) <= rowRadius;
}

bool IsCanMouseFamily(const EnemyBase& e) {
    return e.enemyId == "can_mouse" || e.enemyId == "undersea_can_mouse";
}

// Unified upstream `bomb_hit_enemy` settlement:
// BOSS only takes TrueDamage (never ash-executed / never ash VFX); dead/empty targets
// are skipped without VFX; undropped can_mouse drops its can; non-boss ash-proof
// targets above the damage threshold only take TrueDamage; everything else is
// ash-killed with the ash VFX. Returns true when the target is still alive.
bool BombHitEnemy(BattleWorld& world, EnemyBase& e, float dmg,
                  bool ignoreImmune = false,
                  const char* ashVfx = "spr_mouse_ash_death",
                  int dropFlameValue = 0) {
    if (!e.alive || e.hp <= 0.0f) {
        return false;
    }
    if (e.isBoss) {
        e.OnTakeDamage(world, dmg, DamageType::TrueDamage);
        return true;
    }
    if (IsCanMouseFamily(e) && e.state != EnemyState::Acting &&
        e.state != EnemyState::Dead &&
        e.spriteName.find("_with_can") != std::string::npos) {
        e.OnTakeDamage(world, 0.0f, DamageType::Ash);
        return true;
    }
    const bool onlyDamage = ignoreImmune ? (e.hp > dmg) : (e.ashProof && e.hp > dmg);
    if (onlyDamage) {
        e.OnTakeDamage(world, dmg, DamageType::TrueDamage);
        if (dropFlameValue > 0) {
            world.SpawnFlame(e.x, e.y - 30.0f, e.y + 10.0f, dropFlameValue);
        }
        return true;
    }
    if (ashVfx != nullptr && ashVfx[0] != '\0') {
        BattleEventBus::Instance().EmitVfx(ashVfx, e.x, e.y + 14.0f, 1.6f, 90);
    }
    SpriteAnimSystem::NotifyEnemyAshKilled(e.id);
    e.hp = 0.0f;
    if (dropFlameValue > 0) {
        world.SpawnFlame(e.x, e.y - 30.0f, e.y + 10.0f, dropFlameValue);
    }
    return false;
}

bool IsStealthedGhost(const BattleWorld& world, const EnemyBase& e) {
    if (e.enemyId != "ghost_mouse") {
        return false;
    }
    const GridCoord eg = world.WorldToGrid(e.x, e.y);
    const int er = eg.valid ? eg.row : e.gridRow;
    const int ec = eg.valid ? eg.col : e.gridCol;
    int minDis = 10;
    for (const auto& up : world.GetCards()) {
        const CardBase* c = up.get();
        if (!c || !c->alive || c->hp <= 0.0f) {
            continue;
        }
        const int dis = std::abs(c->gridRow - er) + std::abs(c->gridCol - ec);
        if (c->cardId == "oil_lamp") {
            minDis = std::min(minDis, (c->shape >= 1) ? 0 : dis);
        } else if (c->cardId == "brazier" || c->cardId == "brazier_taurus") {
            if (dis == 0) {
                minDis = std::min(minDis, 1);
            } else if (dis == 1) {
                minDis = std::min(minDis, 4);
            }
        }
    }
    return minDis > 2;
}

bool IsSubmergedDiver(const BattleWorld& world, const EnemyBase& e) {
    if (e.feature == TargetFeature::Underwater) {
        return true;
    }
    if ((e.enemyId == "diver_mouse" && e.spriteName == "spr_diver_mouse") ||
        e.enemyId == "undersea_diver_mouse") {
        const GridCoord gc = world.WorldToGrid(e.x, e.y);
        const GridCell* cell = world.GetCell(gc.col, gc.row);
        return cell != nullptr && cell->terrain == TerrainType::Water &&
               e.state != EnemyState::Attack && !e.isFrozen && !e.isStun;
    }
    return false;
}

bool IsSlowdownImmuneEnemy(const EnemyBase& e) {
    const std::string& id = e.enemyId;
    return id == "garbage_track_mouse" ||
           id == "snail_mouse" ||
           id == "suv_mouse" ||
           id == "trojan_horse" ||
           id == "aircraft_carrier" ||
           id == "undersea_submarine" ||
           id == "undersea_submarine_1" ||
           id == "undersea_submarine_2" ||
           id == "dragon_boat_mouse" ||
           id == "flagship_mouse" ||
           id == "rowboat_mouse" ||
           id == "electric_jellyfish_bullet" ||
           id == "jellyfish_bullet" ||
           id == "irritable_jack_fire_mouse" ||
           id == "mermaid_mary_wave" ||
           id == "mermaid_wave" ||
           id == "pharaoh_scarab" ||
           id == "war_god_duck" ||
           id == "war_god_soldier" ||
           id == "war_god_wood" ||
           id == "xiaoming_text" ||
           id == "angelababy_diamond" ||
           id == "barrier" ||
           id == "pharaoh_coffin" ||
           id == "snow_giant_mouse_grave" ||
           id == "ice_giant_mouse_ice_spike" ||
           id == "ice_giant_mouse_ice_barrier" ||
           id == "beverage_skill_1_bullet" ||
           id == "pete_spike" ||
           id == "hot_vajra_spike";
}

bool IsFreezeStunImmuneEnemy(const EnemyBase& e) {
    if (e.isBoss || IsSlowdownImmuneEnemy(e)) {
        return true;
    }
    const std::string& id = e.enemyId;
    return id == "baron_bats" ||
           id == "captain_rainbow" ||
           id == "iron_man" ||
           id == "ice_residue_ball" ||
           id == "messenger_mace" ||
           id == "messenger_poop" ||
           id == "pete_claw" ||
           id == "travel_record_moon" ||
           id == "snowball_mouse_ball" ||
           id == "irritable_jack_rock";
}

bool IsDodgingDancer(const EnemyBase& e) {
    if (e.enemyId != "non_mainstream_mouse" && e.enemyId != "little_monster_mouse") {
        return false;
    }
    if (e.isFrozen || e.isStun || e.isScare || e.state == EnemyState::Attack) {
        return false;
    }
    return e.state == EnemyState::Acting || e.spriteName.find("_dance_") != std::string::npos;
}

bool CanHitNormal(const BattleWorld& world, const EnemyBase& e, bool allowPierceDancer = true) {
    if (e.feature == TargetFeature::Air ||
        e.feature == TargetFeature::Underground ||
        e.state == EnemyState::Dig) {
        return false;
    }
    if (IsSubmergedDiver(world, e) || IsStealthedGhost(world, e)) {
        return false;
    }
    if (!allowPierceDancer && IsDodgingDancer(e)) {
        return false;
    }
    return true;
}

bool CanHitThrow(const BattleWorld& world, const EnemyBase& e) {
    if (e.feature == TargetFeature::Air ||
        e.feature == TargetFeature::Underground ||
        e.state == EnemyState::Dig) {
        return false;
    }
    if (IsStealthedGhost(world, e)) {
        return false;
    }
    return true;
}

bool CanHitAirAndGround(const BattleWorld& world, const EnemyBase& e) {
    if (e.feature == TargetFeature::Underground || e.state == EnemyState::Dig) {
        return false;
    }
    if (IsSubmergedDiver(world, e) || IsStealthedGhost(world, e)) {
        return false;
    }
    return true;
}

EnemyBase* FindNearestRowTarget(BattleWorld& world, int row, float minX, float maxDist,
                                bool throwMode) {
    EnemyBase* best = nullptr;
    for (const auto& up : world.GetEnemies()) {
        EnemyBase* e = up.get();
        if (!e || !e->alive || e->hp <= 0.0f || e->gridRow != row) {
            continue;
        }
        const float dx = e->x - minX;
        if (dx < 0.0f || dx > maxDist) {
            continue;
        }
        if (throwMode ? !CanHitThrow(world, *e) : !CanHitNormal(world, *e)) {
            continue;
        }
        if (best == nullptr || e->x < best->x) {
            best = e;
        }
    }
    return best;
}

// Upstream v3.2.0 fix: curry_lobster_cannon cannot target or damage underground or stealthed enemies.
bool IsCurryUnhittable(const BattleWorld& world, const EnemyBase& e) {
    return e.feature == TargetFeature::Underground ||
           e.state == EnemyState::Dig ||
           IsStealthedGhost(world, e);
}

bool HasSodaBubbleOrWater(BattleWorld& world, int col, int row) {
    if (const GridCell* cell = world.GetCell(col, row)) {
        if (cell->terrain == TerrainType::Water) {
            return true;
        }
    }
    for (const auto& up : world.GetCards()) {
        const CardBase* c = up.get();
        if (c && c->alive && c->cardId == "soda_bubble" &&
            c->gridCol == col && c->gridRow == row) {
            return true;
        }
    }
    return false;
}

void RelocateCardLayer(BattleWorld& world, CardBase& card, CardLayer desiredLayer) {
    GridCell* cell = world.GetCellMutable(card.gridCol, card.gridRow);
    if (!cell) return;
    const int curIdx = static_cast<int>(card.layer);
    const int dstIdx = static_cast<int>(desiredLayer);
    if (curIdx == dstIdx) return;
    if (cell->cardLayers[dstIdx] == kInvalidEntityId) {
        if (cell->cardLayers[curIdx] == card.id) {
            cell->cardLayers[curIdx] = kInvalidEntityId;
        }
        cell->cardLayers[dstIdx] = card.id;
        card.layer = desiredLayer;
        card.depth = -(static_cast<float>(card.gridRow) * 45.0f) -
                     static_cast<float>(desiredLayer) * 2.0f;
    }
}

void ApplyBrazierAndBounce(BattleWorld& world, BulletBase& b, bool anyRowBrazier, bool anyRowBounce) {
    if (b.collidesBrazier && b.burnt < b.maxBurn) {
        for (const auto& up : world.GetCards()) {
            const CardBase* c = up.get();
            if (!c || !c->alive || (c->cardId != "brazier" && c->cardId != "brazier_taurus")) continue;
            if (!anyRowBrazier && c->gridRow != b.row) continue;
            if (b.brazierVisited.count(c->id) > 0) continue;
            const bool yMatch = !anyRowBrazier || (std::fabs((c->y - 36.0f) - b.y) <= 62.0f);
            if (std::fabs(c->x - b.x) <= 44.0f && yMatch) {
                b.brazierVisited.insert(c->id);
                ++b.burnt;
                if (b.maxBurn >= 2 && b.burnt == 1) {
                    b.damageType = DamageType::Normal;
                    b.spriteName = "spr_xiaolongbao_bullet";
                } else {
                    const float mult = (c->atk > 1.0f) ? c->atk : 2.0f;
                    b.damage *= mult;
                    b.damageType = DamageType::Fire;
                    b.spriteName = "spr_fire_bullet";
                }
                BattleEventBus::Instance().EmitSfx("snd_bullet_burnt", 0.65f);
                break;
            }
        }
    }
    if (b.collidesBounce && !b.bounced) {
        for (const auto& up : world.GetCards()) {
            const CardBase* c = up.get();
            if (!c || !c->alive || c->cardId != "cherry_pudding") continue;
            if (!anyRowBounce && c->gridRow != b.row) continue;
            const bool yMatch = !anyRowBounce || (std::fabs((c->y - 36.0f) - b.y) <= 62.0f);
            if (std::fabs(c->x - b.x) <= 48.0f && yMatch &&
                (b.vx < 0.0f || std::fabs(b.vy) > 0.1f)) {
                b.bounced = true;
                b.vx = -b.vx;
                b.vy = -b.vy;
                b.damage += std::max(0.0f, c->atk);
                break;
            }
        }
    }
}

void ApplyFruitTartBonusIfEligible(BattleWorld& world, BulletBase& b) {
    if (!b.usesAtkBonus || b.atkModified) return;
    float bestBonus = -1.0f;
    for (const auto& up : world.GetCards()) {
        const CardBase* c = up.get();
        if (!c || !c->alive || c->cardId != "fruit_tart") continue;
        const bool sameRowLeft = (c->gridRow == b.row && c->shape <= 0 && c->x >= b.x);
        const bool sameRowAny = (c->gridRow == b.row && c->shape == 1);
        const bool threeRowAny = (std::abs(c->gridRow - b.row) <= 1 && c->shape >= 2);
        if (sameRowLeft || sameRowAny || threeRowAny) {
            if (c->atk > bestBonus) {
                bestBonus = c->atk;
            }
        }
    }
    if (bestBonus > 0.0f) {
        b.damage *= bestBonus;
        b.atkModified = true;
    }
}

// ===========================================================================
// Custom Bullets (all prefixed with p4b_bullet_*)
// ===========================================================================

// 1. Oden Pot Fume Bullets (horizontal 4-col, vertical +-4-row, and shape-2 full cross)
class OdenFumeBullet : public BulletBase {
public:
    enum class Mode : uint8_t { Horiz4, Vert4, FullCross };
    explicit OdenFumeBullet(Mode mode) : mode_(mode) {}

    void OnCreate(BattleWorld& /*world*/) override {
        collidesEnemy = false;
        damageType = DamageType::Pierce;
        vx = 0.0f;
        vy = 0.0f;
        shape_ = g_pendingBullet.active ? g_pendingBullet.shape : (mode_ == Mode::FullCross ? 2 : 0);
        startCol_ = g_pendingBullet.active ? g_pendingBullet.startCol : 0;
        if (mode_ == Mode::FullCross || shape_ >= 2) {
            spriteName = "spr_odenpot_bullet_2";
        } else if (shape_ == 1) {
            spriteName = "spr_odenpot_bullet_1";
        } else {
            spriteName = "spr_odenpot_bullet";
        }
        if (mode_ == Mode::Vert4 && shape_ < 2) {
            SpriteAnimSystem::SetBulletVisualTransform(id, -kPi * 0.5f, 1.0f, 1.0f);
        }
    }

    void OnStep(BattleWorld& world) override {
        if (world.IsPaused() || !alive) return;
        ++timer;
        if (timer == 2 && shape_ < 2) {
            bool hitAny = false;
            for (const auto& up : world.GetEnemies()) {
                EnemyBase* e = up.get();
                if (!e || !e->alive || e->hp <= 0.0f) continue;
                if (!CanHitNormal(world, *e)) continue;
                bool inArea = false;
                if (mode_ == Mode::Horiz4) {
                    const float dx = e->x - x;
                    inArea = (e->gridRow == row && dx >= -40.0f && dx <= 4.5f * kGridCellSizeX);
                } else if (mode_ == Mode::Vert4) {
                    inArea = (std::abs(e->gridRow - row) <= 4 && std::fabs(e->x - x) <= 100.0f);
                } else {
                    inArea = (std::fabs(e->x - x) <= 100.0f ||
                              (e->gridRow == row && std::fabs(e->x - x) <= 10.0f * kGridCellSizeX));
                }
                if (inArea) {
                    e->OnTakeDamage(world, damage, DamageType::Pierce);
                    hitAny = true;
                }
            }
            if (hitAny) {
                BattleEventBus::Instance().EmitSfx("snd_hit3", 0.50f);
            }
        }
        if (timer >= 20) {
            alive = false;
        }
    }

private:
    Mode mode_ = Mode::Horiz4;
    int shape_ = 0;
    int startCol_ = 0;
};

// 2. Dragon Fruit & Rabbit Lantern lingering grid burn tile/area bullet
class LingeringBurnZoneBullet : public BulletBase {
public:
    explicit LingeringBurnZoneBullet(bool isLantern) : isLantern_(isLantern) {}

    void OnCreate(BattleWorld& world) override {
        collidesEnemy = false;
        damageType = DamageType::Fire;
        vx = 0.0f;
        vy = 0.0f;
        shape_ = g_pendingBullet.active ? g_pendingBullet.shape : 0;
        const GridCoord gc = world.WorldToGrid(x, y);
        centerCol_ = gc.col;
        centerRow_ = gc.valid ? gc.row : row;
        if (isLantern_) {
            spriteName = "spr_rabbit_lantern_effect";
            radiusCells_ = 1;
            maxFrames_ = (shape_ >= 1) ? 300 : 180;
            includeAir_ = true;
        } else {
            spriteName = "spr_burn_effect";
            radiusCells_ = (shape_ >= 2) ? 2 : 1;
            maxFrames_ = 60;
            includeAir_ = (shape_ >= 1);
        }
    }

    void OnStep(BattleWorld& world) override {
        if (world.IsPaused() || !alive) return;
        ++timer;
        if (timer <= maxFrames_ && (timer % 3 == 0)) {
            const bool hitAll = isLantern_ || (shape_ >= 1);
            for (const auto& up : world.GetEnemies()) {
                EnemyBase* e = up.get();
                if (!e || !e->alive || e->hp <= 0.0f) continue;
                if (!hitAll) {
                    if (e->feature == TargetFeature::Air || IsStealthedGhost(world, *e)) {
                        continue;
                    }
                }
                const GridCoord eg = world.WorldToGrid(e->x, e->y);
                const int er = eg.valid ? eg.row : e->gridRow;
                const int ec = eg.valid ? eg.col : e->gridCol;
                if (std::abs(er - centerRow_) <= radiusCells_ &&
                    std::abs(ec - centerCol_) <= radiusCells_) {
                    if (!e->isBoss && !e->ashProof && e->hp <= damage) {
                        BattleEventBus::Instance().EmitVfx(
                            "spr_mouse_ash_death", e->x, e->y + 14.0f, 1.6f, 90);
                        SpriteAnimSystem::NotifyEnemyAshKilled(e->id);
                        e->hp = 0.0f;
                    } else {
                        e->OnTakeDamage(world, damage, DamageType::Fire);
                    }
                }
            }
        }
        if (timer >= maxFrames_ + 15) {
            alive = false;
        }
    }

private:
    bool isLantern_ = false;
    int shape_ = 0;
    int centerCol_ = 0;
    int centerRow_ = 0;
    int radiusCells_ = 1;
    int maxFrames_ = 60;
    bool includeAir_ = false;
};

// 3. Durian Spike Pulse Zone (3x3 or 5x5 spike damage + chill at shape >= 1)
class DurianSpikeZoneBullet : public BulletBase {
public:
    void OnCreate(BattleWorld& world) override {
        collidesEnemy = false;
        damageType = DamageType::Pierce;
        spriteName = "spr_durian_effect";
        vx = 0.0f;
        vy = 0.0f;
        shape_ = g_pendingBullet.active ? g_pendingBullet.shape : 0;
        radiusCells_ = (shape_ >= 2) ? 2 : 1;
        const GridCoord gc = world.WorldToGrid(x, y);
        centerCol_ = gc.col;
        centerRow_ = gc.valid ? gc.row : row;
    }

    void OnStep(BattleWorld& world) override {
        if (world.IsPaused() || !alive) return;
        ++timer;
        if (timer == 20) {
            bool hitAny = false;
            for (const auto& up : world.GetEnemies()) {
                EnemyBase* e = up.get();
                if (!e || !e->alive || e->hp <= 0.0f) continue;
                if (!CanHitThrow(world, *e)) continue;
                const GridCoord eg = world.WorldToGrid(e->x, e->y);
                const int er = eg.valid ? eg.row : e->gridRow;
                const int ec = eg.valid ? eg.col : e->gridCol;
                if (std::abs(er - centerRow_) <= radiusCells_ &&
                    std::abs(ec - centerCol_) <= radiusCells_) {
                    e->OnTakeDamage(world, damage, DamageType::Pierce);
                    if (shape_ >= 1 && !IsSlowdownImmuneEnemy(*e)) {
                        e->iceTimer = std::max(e->iceTimer, 240);
                        e->isSlowdown = true;
                    }
                    hitAny = true;
                }
            }
            if (hitAny) {
                BattleEventBus::Instance().EmitSfx("snd_hit3", 0.55f);
            }
        }
        if (timer >= 42) {
            alive = false;
        }
    }

private:
    int shape_ = 0;
    int radiusCells_ = 1;
    int centerCol_ = 0;
    int centerRow_ = 0;
};

// 4. Golden Bull Charging Bullet (bull_firework)
class BullChargeBullet : public BulletBase {
public:
    void OnCreate(BattleWorld& /*world*/) override {
        collidesEnemy = false;
        damageType = DamageType::Ash;
        const int sh = g_pendingBullet.active ? g_pendingBullet.shape : 0;
        vx = g_pendingBullet.active ? g_pendingBullet.vx : 8.0f;
        vy = 0.0f;
        moveSpeed = std::fabs(vx);
        spriteName = ShapeSuffixSprite("spr_bull_firework_bullet", sh, 2);
    }

    void OnStep(BattleWorld& world) override {
        if (world.IsPaused() || !alive) return;
        ++timer;
        x += vx;
        for (const auto& up : world.GetEnemies()) {
            EnemyBase* e = up.get();
            if (!e || !e->alive || e->hp <= 0.0f) continue;
            if (e->gridRow != row) continue;
            if (hitIds_.count(e->id) > 0) continue;
            if (std::fabs(e->x - x) <= 58.0f) {
                hitIds_.insert(e->id);
                const float dmg = damage > 0.0f ? damage : 900.0f;
                BombHitEnemy(world, *e, dmg);
                BattleEventBus::Instance().EmitSfx("snd_hit3", 0.60f);
            }
        }
        if (x > 2250.0f || x < -150.0f) {
            alive = false;
        }
    }

    bool IsOutOfBounds() const override {
        return x > 2250.0f || x < -150.0f || y > 1300.0f || y < -200.0f;
    }

private:
    std::unordered_set<EntityId> hitIds_;
};

// 5. King Bun Horizontal & Vertical Bullets (normal & 2-stage ice, brazier-ignitable)
class KingBunBullet : public BulletBase {
public:
    KingBunBullet(bool isIce, bool vertical) : isIce_(isIce), vertical_(vertical) {}

    void OnCreate(BattleWorld& world) override {
        collidesEnemy = false;
        collidesBrazier = true;
        collidesBounce = true;
        if (isIce_) {
            spriteName = "spr_icelongbao_bullet";
            damageType = DamageType::Ice;
            maxBurn = 2;
            burnDamageLevel = 2;
        } else {
            spriteName = "spr_xiaolongbao_bullet";
            damageType = DamageType::Normal;
            maxBurn = 1;
            burnDamageLevel = 1;
        }
        if (vertical_) {
            collidesEnemy = false;
            collidesObstacle = false;
            vx = 0.0f;
            vy = g_pendingBullet.active ? g_pendingBullet.vy : 8.0f;
            moveSpeed = std::fabs(vy);
            col_ = world.WorldToGrid(x, y).col;
            SpriteAnimSystem::SetBulletVisualTransform(
                id, (vy > 0.0f) ? (kPi * 0.5f) : (-kPi * 0.5f), 1.0f, 1.0f);
        } else {
            collidesEnemy = true;
            collidesObstacle = true;
            vx = g_pendingBullet.active ? g_pendingBullet.vx : 8.5f;
            vy = 0.0f;
            moveSpeed = std::fabs(vx);
            SpriteAnimSystem::SetBulletVisualTransform(
                id, (vx < 0.0f) ? kPi : 0.0f, 1.0f, 1.0f);
        }
    }

    void OnStep(BattleWorld& world) override {
        if (world.IsPaused() || !alive) return;
        if (!vertical_) {
            BulletBase::OnStep(world);
            if (alive) {
                SpriteAnimSystem::SetBulletVisualTransform(
                    id, (vx < 0.0f) ? kPi : 0.0f, 1.0f, 1.0f);
            }
            return;
        }
        ApplyBrazierAndBounce(world, *this, true, true);
        SpriteAnimSystem::SetBulletVisualTransform(
            id, (vy > 0.0f) ? (kPi * 0.5f) : (-kPi * 0.5f), 1.0f, 1.0f);
        ++timer;
        x += vx;
        y += vy;
        EnemyBase* best = nullptr;
        for (const auto& up : world.GetEnemies()) {
            EnemyBase* e = up.get();
            if (!e || !e->alive || e->hp <= 0.0f) continue;
            if (!CanHitNormal(world, *e, false)) continue;
            if (std::fabs(e->x - x) <= 52.0f && std::fabs((e->y - 40.0f) - y) <= 58.0f) {
                best = e;
                break;
            }
        }
        if (best) {
            OnHitEnemy(world, *best);
        } else if (IsOutOfBounds()) {
            alive = false;
        }
    }

    void OnHitEnemy(BattleWorld& world, EnemyBase& enemy) override {
        const bool iceHit = (damageType == DamageType::Ice);
        BulletBase::OnHitEnemy(world, enemy);
        if (iceHit && IsSlowdownImmuneEnemy(enemy)) {
            enemy.iceTimer = 0;
            enemy.isSlowdown = false;
        }
        const bool fireHit = (damageType == DamageType::Fire);
        const char* vfx = fireHit ? "spr_fire_bullet_effect"
                        : (damageType == DamageType::Ice) ? "spr_icelongbao_bullet_effect"
                                                          : "spr_xiaolongbao_bullet_effect";
        BattleEventBus::Instance().EmitVfx(
            vfx, x, y, 1.5f, fireHit ? 25 : (damageType == DamageType::Ice ? 20 : 12));
        BattleEventBus::Instance().EmitSfx(
            fireHit ? "snd_fire_hit" : "snd_hit1", 0.55f);
    }

    bool IsOutOfBounds() const override {
        return x > 2200.0f || y > 1200.0f || x < 0.0f || y < -200.0f;
    }

private:
    bool isIce_ = false;
    bool vertical_ = false;
    int col_ = 0;
};

// 6. Tang Hu Lu Anti-Air Homing Bullet
class TanghuluHomingBullet : public BulletBase {
public:
    void OnCreate(BattleWorld& /*world*/) override {
        collidesEnemy = false;
        targetType = TargetFeature::Air;
        damageType = DamageType::Pierce;
        moveSpeed = 10.0f;
        const int sh = g_pendingBullet.active ? g_pendingBullet.shape : 0;
        targetId_ = g_pendingBullet.active ? g_pendingBullet.targetEnemyId : kInvalidEntityId;
        spriteName = ShapeSuffixSprite("spr_tanghulu_bullet", sh, 2);
        vx = 10.0f;
        vy = -2.0f;
        SpriteAnimSystem::SetBulletVisualTransform(id, 0.0f, 1.0f, 1.0f);
    }

    void OnStep(BattleWorld& world) override {
        if (world.IsPaused() || !alive) return;
        ++timer;
        // Upstream obj_tanghulu_bullet/Step_0.gml: image_angle = -timer * 6
        SpriteAnimSystem::SetBulletVisualTransform(
            id, 6.0f * static_cast<float>(timer) * kDegToRad, 1.0f, 1.0f);

        // Acquire or upgrade to leftmost highest-maxHp airborne enemy (skipping stealthed ghosts)
        EnemyBase* bestAir = nullptr;
        for (const auto& up : world.GetEnemies()) {
            EnemyBase* e = up.get();
            if (!e || !e->alive || e->hp <= 0.0f) continue;
            if (e->feature != TargetFeature::Air || IsStealthedGhost(world, *e)) continue;
            if (!bestAir || e->x < bestAir->x ||
                (std::fabs(e->x - bestAir->x) < 1.0f && e->maxHp > bestAir->maxHp)) {
                bestAir = e;
            }
        }
        EnemyBase* cur = world.FindEnemy(targetId_);
        if (!cur || !cur->alive || cur->hp <= 0.0f ||
            cur->feature != TargetFeature::Air || IsStealthedGhost(world, *cur)) {
            cur = bestAir;
        } else if (bestAir && bestAir->x + 20.0f < cur->x) {
            cur = bestAir;
        }

        if (cur) {
            targetId_ = cur->id;
            const float dx = cur->x - x;
            const float dy = (cur->y - 53.0f) - y;
            const float dist = std::sqrt(dx * dx + dy * dy);
            if (dist <= 48.0f) {
                cur->OnTakeDamage(world, damage, DamageType::Pierce);
                BattleEventBus::Instance().EmitVfx("spr_tanghulu_bullet_effect", x, y, 1.6f, 28);
                BattleEventBus::Instance().EmitSfx("snd_hit2", 0.65f);
                alive = false;
                return;
            }
            vx = (dx / dist) * moveSpeed;
            vy = (dy / dist) * moveSpeed;
        }

        x += vx;
        y += vy;
        if (IsOutOfBounds()) {
            alive = false;
        }
    }

    bool IsOutOfBounds() const override {
        return x > 2200.0f || y > 1200.0f || x < -200.0f || y < -200.0f;
    }

private:
    EntityId targetId_ = kInvalidEntityId;
};

// 7. Beef Hotpot 2-Second Sustained Pierce Steam Zone (4 tiles at shape 0, 5 tiles at shape >= 1)
class BeefHotpotSteamBullet : public BulletBase {
public:
    void OnCreate(BattleWorld& /*world*/) override {
        collidesEnemy = false;
        damageType = DamageType::Pierce;
        spriteName = "spr_burn_effect";
        vx = 0.0f;
        vy = 0.0f;
        shape_ = g_pendingBullet.active ? g_pendingBullet.shape : 0;
        reachPx_ = ((shape_ >= 1) ? 5.5f : 4.5f) * kGridCellSizeX;
    }

    void OnStep(BattleWorld& world) override {
        if (world.IsPaused() || !alive) return;
        ++timer;
        if (timer % 12 == 1) {
            bool hitAny = false;
            for (const auto& up : world.GetEnemies()) {
                EnemyBase* e = up.get();
                if (!e || !e->alive || e->hp <= 0.0f) continue;
                if (e->gridRow != row) continue;
                if (!CanHitNormal(world, *e)) continue;
                const float dx = e->x - x;
                if (dx >= -25.0f && dx <= reachPx_) {
                    if (!e->isBoss && !e->ashProof && e->hp <= damage) {
                        BattleEventBus::Instance().EmitVfx(
                            "spr_mouse_ash_death", e->x, e->y + 14.0f, 1.6f, 90);
                        SpriteAnimSystem::NotifyEnemyAshKilled(e->id);
                        e->hp = 0.0f;
                    } else {
                        e->OnTakeDamage(world, damage, DamageType::Pierce);
                    }
                    hitAny = true;
                }
            }
            if (hitAny) {
                BattleEventBus::Instance().EmitSfx("snd_fire_hit", 0.50f);
            }
        }
        if (timer >= 120) {
            alive = false;
        }
    }

private:
    int shape_ = 0;
    float reachPx_ = 4.5f * kGridCellSizeX;
};

// 8. Spicy Pot 3-Row Sweeping Fire Wave (with upstream edge-lane 2x bonus!)
class SpicyPotWaveBullet : public BulletBase {
public:
    void OnCreate(BattleWorld& world) override {
        collidesEnemy = false;
        damageType = DamageType::Pierce;
        spriteName = "spr_spicypot_bullet";
        moveSpeed = 8.0f;
        vx = 8.0f;
        vy = 0.0f;
        shape_ = g_pendingBullet.active ? g_pendingBullet.shape : 0;
        const int initRow = (world.GetRows() > 0) ? std::clamp(row, 0, world.GetRows() - 1) : 0;
        const float initLaneY = (world.GetRows() > 0) ? world.GridToWorld(0, initRow).y : y;
        startCol_ = g_pendingBullet.active ? g_pendingBullet.startCol : world.WorldToGrid(x, initLaneY).col;
    }

    void OnStep(BattleWorld& world) override {
        if (world.IsPaused() || !alive) return;
        ++timer;
        x += vx;
        const int clampedRow = (world.GetRows() > 0) ? std::clamp(row, 0, world.GetRows() - 1) : 0;
        const float laneY = (world.GetRows() > 0) ? world.GridToWorld(0, clampedRow).y : y;
        const int curCol = world.WorldToGrid(x, laneY).col;
        const int maxCols = (shape_ >= 1) ? 5 : 4;
        if (curCol >= startCol_ + maxCols) {
            disabled_ = true;
        }
        if (!disabled_) {
            const bool isEdgeRow = (row == 0 || row == world.GetRows() - 1);
            for (const auto& up : world.GetEnemies()) {
                EnemyBase* e = up.get();
                if (!e || !e->alive || e->hp <= 0.0f) continue;
                if (std::abs(e->gridRow - row) > 1) continue;
                if (!CanHitNormal(world, *e)) continue;
                if (hitIds_.count(e->id) > 0) continue;
                if (std::fabs(e->x - x) <= 54.0f) {
                    hitIds_.insert(e->id);
                    const float dealt = (isEdgeRow && e->gridRow == row) ? (damage * 2.0f) : damage;
                    if (!e->isBoss && !e->ashProof && e->hp <= dealt) {
                        BattleEventBus::Instance().EmitVfx(
                            "spr_mouse_ash_death", e->x, e->y + 14.0f, 1.6f, 90);
                        SpriteAnimSystem::NotifyEnemyAshKilled(e->id);
                        e->hp = 0.0f;
                    } else {
                        e->OnTakeDamage(world, dealt, DamageType::Fire);
                    }
                    BattleEventBus::Instance().EmitSfx("snd_fire_hit", 0.55f);
                }
            }
        } else {
            ++fadeTimer_;
            if (fadeTimer_ >= 10) {
                alive = false;
            }
        }
        if (IsOutOfBounds()) {
            alive = false;
        }
    }

private:
    int shape_ = 0;
    int startCol_ = 0;
    bool disabled_ = false;
    int fadeTimer_ = 0;
    std::unordered_set<EntityId> hitIds_;
};

// 9. Pan-Fried Bun Lingering Sizzle Zone + Lobbed Bun Projectile
class PanFriedSizzleBullet : public BulletBase {
public:
    void OnCreate(BattleWorld& /*world*/) override {
        collidesEnemy = false;
        damageType = DamageType::Fire;
        vx = 0.0f;
        vy = 0.0f;
        shape_ = g_pendingBullet.active ? g_pendingBullet.shape : 0;
        spriteName = (shape_ >= 1) ? "spr_panfriedbun_bullet_effect_2"
                                   : "spr_panfriedbun_bullet_effect";
    }

    void OnStep(BattleWorld& world) override {
        if (world.IsPaused() || !alive) return;
        ++timer;
        // 19-frame appear -> 120-frame active sizzle -> 24-frame disappear
        if (timer >= 20 && timer < 140 && ((timer - 20) % 12 == 0)) {
            const bool isEdgeRow = (row == 0 || row == world.GetRows() - 1);
            bool hitAny = false;
            for (const auto& up : world.GetEnemies()) {
                EnemyBase* e = up.get();
                if (!e || !e->alive || e->hp <= 0.0f) continue;
                if (!CanHitThrow(world, *e)) continue;
                bool inZone = false;
                if (shape_ < 1) {
                    inZone = (e->gridRow == row && std::fabs(e->x - x) <= 1.5f * kGridCellSizeX) ||
                             (std::abs(e->gridRow - row) <= 1 && std::fabs(e->x - x) <= 100.0f);
                } else {
                    inZone = (std::abs(e->gridRow - row) <= 1 && std::fabs(e->x - x) <= 200.0f);
                }
                if (inZone) {
                    const float dealt = (isEdgeRow && e->gridRow == row) ? (damage * 2.0f) : damage;
                    if (!e->isBoss && !e->ashProof && e->hp <= dealt) {
                        BattleEventBus::Instance().EmitVfx(
                            "spr_mouse_ash_death", e->x, e->y + 14.0f, 1.6f, 90);
                        SpriteAnimSystem::NotifyEnemyAshKilled(e->id);
                        e->hp = 0.0f;
                    } else {
                        e->OnTakeDamage(world, dealt, DamageType::Fire);
                    }
                    hitAny = true;
                }
            }
            if (hitAny) {
                BattleEventBus::Instance().EmitSfx("snd_fire_hit", 0.50f);
            }
        }
        if (timer >= 164) {
            alive = false;
        }
    }

private:
    int shape_ = 0;
};

class PanFriedLobBullet : public BulletBase {
public:
    void OnCreate(BattleWorld& world) override {
        collidesEnemy = false;
        usesAtkBonus = false; // Upstream: pan-fried bun is exempt from fruit_tart bonus
        damageType = DamageType::Lobbed;
        shape_ = g_pendingBullet.active ? g_pendingBullet.shape : 0;
        spriteName = ShapeSuffixSprite("spr_panfriedbun_bullet", shape_, 2);
        startX_ = x;
        startY_ = y;
        throwerY_ = g_pendingBullet.active ? g_pendingBullet.throwerY : (y + 55.0f);
        if (g_pendingBullet.active && g_pendingBullet.targetX > x) {
            targetX_ = g_pendingBullet.targetX;
            targetRow_ = (g_pendingBullet.targetRow >= 0) ? g_pendingBullet.targetRow : row;
        } else {
            EnemyBase* e = FindNearestRowTarget(world, row, x, 1100.0f, true);
            targetX_ = e ? e->x : (x + 360.0f);
            targetRow_ = row;
        }
        const float dist = std::max(80.0f, targetX_ - startX_);
        flightFrames_ = std::clamp(30.0f + (dist / 1000.0f) * 45.0f, 30.0f, 75.0f);
        SpriteAnimSystem::SetBulletVisualTransform(id, 45.0f * kDegToRad, 1.0f, 1.0f);
    }

    void OnStep(BattleWorld& world) override {
        if (world.IsPaused() || !alive) return;
        ++timer;
        const float gmlAngle = -45.0f - 2.0f * static_cast<float>(timer);
        SpriteAnimSystem::SetBulletVisualTransform(id, -gmlAngle * kDegToRad, 1.0f, 1.0f);
        const float t = static_cast<float>(timer) / flightFrames_;
        x = startX_ + (targetX_ - startX_) * t;
        const WorldPos destPos = world.GridToWorld(0, targetRow_);
        const float groundY = (targetRow_ >= 0 && targetRow_ < world.GetRows()) ? destPos.y : throwerY_;
        const float linearY = startY_ + (groundY - startY_) * std::min(t, 1.0f);
        const float arc = 4.0f * 115.0f * std::min(t, 1.0f) * (1.0f - std::min(t, 1.0f));
        y = linearY - arc;

        // Spawn lingering sizzle zone on direct hit or landing
        bool triggerSplash = (t >= 1.0f);
        float splashX = x;
        int splashRow = targetRow_;
        if (!triggerSplash && t >= 0.25f) {
            for (const auto& up : world.GetEnemies()) {
                EnemyBase* e = up.get();
                if (!e || !e->alive || e->hp <= 0.0f) continue;
                if (!CanHitThrow(world, *e)) continue;
                if (e->gridRow == targetRow_ && std::fabs(e->x - x) <= 44.0f &&
                    std::fabs((e->y - 40.0f) - y) <= 68.0f) {
                    triggerSplash = true;
                    splashX = e->x;
                    splashRow = e->gridRow;
                    break;
                }
            }
        }
        if (triggerSplash) {
            const GridCoord gc = world.WorldToGrid(splashX, groundY);
            const int col = std::clamp(gc.col, 0, std::max(0, world.GetCols() - 1));
            const int r = std::clamp(splashRow, 0, std::max(0, world.GetRows() - 1));
            const WorldPos cellCenter = world.GridToWorld(col, r);
            PendingBulletInit cfg{};
            cfg.shape = shape_;
            SpawnConfiguredBullet(world, "p4b_bullet_pan_sizzle",
                                  cellCenter.x, cellCenter.y, r, damage, DamageType::Fire, cfg);
            alive = false;
        }
    }

private:
    int shape_ = 0;
    int targetRow_ = 0;
    float startX_ = 0.0f;
    float startY_ = 0.0f;
    float targetX_ = 0.0f;
    float throwerY_ = 0.0f;
    float flightFrames_ = 45.0f;
};

// 10. Multi-Angle 2D Bullet (shared by Coal Starfish & Nut Frier)
class AngledSpreadBullet : public BulletBase {
public:
    explicit AngledSpreadBullet(bool isNutFrier) : isNutFrier_(isNutFrier) {}

    void OnCreate(BattleWorld& /*world*/) override {
        collidesEnemy = false;
        collidesBounce = true;
        collidesBrazier = isNutFrier_; // Starfish does not ignite; Nut Frier ignites in any row!
        damageType = DamageType::Normal;
        shape_ = g_pendingBullet.active ? g_pendingBullet.shape : 0;
        vx = g_pendingBullet.active ? g_pendingBullet.vx : 8.0f;
        vy = g_pendingBullet.active ? g_pendingBullet.vy : 0.0f;
        rowRestricted_ = g_pendingBullet.active ? g_pendingBullet.rowRestricted : false;
        moveSpeed = std::sqrt(vx * vx + vy * vy);
        if (isNutFrier_) {
            spriteName = ShapeSuffixSprite("spr_nut_frier_bullet", shape_, 2);
        } else {
            spriteName = ShapeSuffixSprite("spr_coalstarfish_bullet", shape_, 2);
        }
        UpdateFacingTransform();
    }

    void OnStep(BattleWorld& world) override {
        if (world.IsPaused() || !alive) return;
        ++timer;
        ApplyBrazierAndBounce(world, *this, true, true);
        UpdateFacingTransform();
        x += vx;
        y += vy;

        EnemyBase* hit = nullptr;
        for (const auto& up : world.GetEnemies()) {
            EnemyBase* e = up.get();
            if (!e || !e->alive || e->hp <= 0.0f) continue;
            if (!CanHitNormal(world, *e, false)) continue;
            if (rowRestricted_ && e->gridRow != row) continue;
            if (std::fabs(e->x - x) <= 46.0f && std::fabs((e->y - 40.0f) - y) <= 58.0f) {
                if (!hit || e->x < hit->x) {
                    hit = e;
                }
            }
        }
        if (hit) {
            hit->OnTakeDamage(world, damage, damageType);
            if (burnt > 0) {
                BattleEventBus::Instance().EmitVfx("spr_fire_bullet_effect", x, y, 1.5f, 25);
                BattleEventBus::Instance().EmitSfx("snd_fire_hit", 0.55f);
            } else {
                if (isNutFrier_) {
                    BattleEventBus::Instance().EmitVfx(
                        ShapeSuffixSprite("spr_nut_frier_bullet_effect", shape_, 2),
                        x, y, 1.5f, 16);
                }
                BattleEventBus::Instance().EmitSfx("snd_hit1", 0.50f);
            }
            alive = false;
            return;
        }
        if (IsOutOfBounds()) {
            alive = false;
        }
    }

    bool IsOutOfBounds() const override {
        return x > 2200.0f || y > 1200.0f || x < 0.0f || y < -200.0f;
    }

private:
    void UpdateFacingTransform() {
        // spr_nut_frier_bullet faces right (+X); spr_coalstarfish_bullet faces left (-X)
        // unless ignited into right-facing spr_fire_bullet.
        const bool rightFacing = isNutFrier_ || (burnt > 0);
        const float angle = rightFacing ? std::atan2(vy, vx) : (std::atan2(vy, vx) + kPi);
        SpriteAnimSystem::SetBulletVisualTransform(id, angle, 1.0f, 1.0f);
    }

    bool isNutFrier_ = false;
    int shape_ = 0;
    bool rowRestricted_ = false;
};

// 11. Curry Lobster Cannon Sky-Drop Homing Artillery Shell
class CurryLobsterShellBullet : public BulletBase {
public:
    void OnCreate(BattleWorld& world) override {
        collidesEnemy = false;
        damageType = DamageType::Lobbed;
        shape_ = g_pendingBullet.active ? g_pendingBullet.shape : 0;
        targetCol_ = g_pendingBullet.active ? g_pendingBullet.targetCol : 4;
        targetRow_ = g_pendingBullet.active ? g_pendingBullet.targetRow : row;
        spriteName = ShapeSuffixSprite("spr_curry_lobster_cannon_bullet", shape_, 2);
        if (targetCol_ < 0 || targetRow_ < 0) {
            RetargetBestCell(world);
        }
        ascending_ = true;
        vy = -15.0f;
    }

    void OnStep(BattleWorld& world) override {
        if (world.IsPaused() || !alive) return;
        ++timer;
        if (ascending_) {
            vy = -15.0f;
            y -= 15.0f;
            if (y <= -140.0f) {
                ascending_ = false;
                vy = 15.0f;
                if (!HasEnemyInTargetCell(world)) {
                    RetargetBestCell(world);
                }
                const WorldPos tp = world.GridToWorld(
                    std::clamp(targetCol_, 0, std::max(0, world.GetCols() - 1)),
                    std::clamp(targetRow_, 0, std::max(0, world.GetRows() - 1)));
                x = tp.x;
                y = tp.y - 540.0f;
            }
            return;
        }

        // Mid-drop smart retargeting if target cell was cleared (matches GML Step_0.gml!)
        if (!HasEnemyInTargetCell(world)) {
            const WorldPos oldTp = world.GridToWorld(
                std::clamp(targetCol_, 0, std::max(0, world.GetCols() - 1)),
                std::clamp(targetRow_, 0, std::max(0, world.GetRows() - 1)));
            const float yRemaining = std::max(0.0f, (oldTp.y - 15.0f) - y);
            if (RetargetBestCell(world)) {
                const WorldPos newTp = world.GridToWorld(
                    std::clamp(targetCol_, 0, std::max(0, world.GetCols() - 1)),
                    std::clamp(targetRow_, 0, std::max(0, world.GetRows() - 1)));
                x = newTp.x;
                y = (newTp.y - 15.0f) - yRemaining;
            }
        }

        y += 15.0f;
        const WorldPos dest = world.GridToWorld(
            std::clamp(targetCol_, 0, std::max(0, world.GetCols() - 1)),
            std::clamp(targetRow_, 0, std::max(0, world.GetRows() - 1)));
        if (y >= dest.y - 15.0f) {
            for (const auto& up : world.GetEnemies()) {
                EnemyBase* e = up.get();
                if (!e || !e->alive || e->hp <= 0.0f) continue;
                if (IsCurryUnhittable(world, *e)) continue;
                if (std::abs(e->gridRow - targetRow_) > 1) continue;
                const float dx = e->x - x;
                const float dy = e->y - dest.y;
                if (std::sqrt(dx * dx + dy * dy) < 250.0f) {
                    if (IsCanMouseFamily(*e) && e->state != EnemyState::Acting &&
                        e->state != EnemyState::Dead &&
                        e->spriteName.find("_with_can") != std::string::npos) {
                        e->OnTakeDamage(world, 0.0f, DamageType::Ash);
                        continue;
                    }
                    // Upstream curry shell: BOSS, ashProof above threshold, and enemies above
                    // the damage threshold only take damage; weaker targets are ash-destroyed.
                    if (e->isBoss || e->hp > damage) {
                        e->OnTakeDamage(world, damage, DamageType::Lobbed);
                        if (shape_ >= 1 && e->alive && e->hp > 0.0f && !IsSlowdownImmuneEnemy(*e)) {
                            e->iceTimer = std::max(e->iceTimer, 600);
                            e->isSlowdown = true;
                        }
                    } else {
                        BattleEventBus::Instance().EmitVfx(
                            "spr_mouse_ash_death", e->x, e->y + 14.0f, 1.6f, 90);
                        SpriteAnimSystem::NotifyEnemyAshKilled(e->id);
                        e->hp = 0.0f;
                    }
                }
            }
            BattleEventBus::Instance().EmitVfx(
                ShapeSuffixSprite("spr_curry_lobster_cannon_bullet_effect", shape_, 2),
                x + 15.0f, dest.y - 15.0f, 1.8f, 28);
            BattleEventBus::Instance().EmitSfx("snd_lobster_cannon", 0.85f);
            alive = false;
        }
    }

    bool IsOutOfBounds() const override { return false; }

private:
    bool HasEnemyInTargetCell(BattleWorld& world) const {
        for (const auto& up : world.GetEnemies()) {
            const EnemyBase* e = up.get();
            if (e && e->alive && e->hp > 0.0f && !IsCurryUnhittable(world, *e) &&
                e->gridRow == targetRow_ && e->gridCol == targetCol_) {
                return true;
            }
        }
        return false;
    }

    bool RetargetBestCell(BattleWorld& world) {
        const EnemyBase* best = nullptr;
        for (const auto& up : world.GetEnemies()) {
            const EnemyBase* e = up.get();
            if (!e || !e->alive || e->hp <= 0.0f) continue;
            if (IsCurryUnhittable(world, *e)) continue;
            if (!best || e->maxHp > best->maxHp ||
                (e->maxHp == best->maxHp && e->x < best->x)) {
                best = e;
            }
        }
        if (!best) return false;
        targetCol_ = std::clamp(best->gridCol, 0, std::max(0, world.GetCols() - 1));
        targetRow_ = std::clamp(best->gridRow, 0, std::max(0, world.GetRows() - 1));
        return true;
    }

    int shape_ = 0;
    int targetCol_ = 0;
    int targetRow_ = 0;
    bool ascending_ = true;
};

// 12. Parabolic Splash Pult Bullet (shared by Sugar Ball Pult & Roast Lizard Pult)
class SplashPultBullet : public BulletBase {
public:
    explicit SplashPultBullet(bool isLizard) : isLizard_(isLizard) {}

    void OnCreate(BattleWorld& world) override {
        collidesEnemy = false;
        usesAtkBonus = true; // Boosted by fruit_tart!
        damageType = DamageType::Lobbed;
        shape_ = g_pendingBullet.active ? g_pendingBullet.shape : 0;
        if (isLizard_) {
            spriteName = ShapeSuffixSprite("spr_roast_lizard_pult_bullet", shape_, 2);
        } else {
            spriteName = ShapeSuffixSprite("spr_sugar_ball_pult_bullet", shape_, 2);
        }
        startX_ = x;
        startY_ = y;
        targetId_ = g_pendingBullet.active ? g_pendingBullet.targetEnemyId : kInvalidEntityId;
        targetRow_ = (g_pendingBullet.active && g_pendingBullet.targetRow >= 0)
                         ? g_pendingBullet.targetRow
                         : row;
        row = std::clamp(targetRow_, 0, std::max(0, world.GetRows() - 1));

        EnemyBase* target = world.FindEnemy(targetId_);
        if (target && !CanHitThrow(world, *target)) {
            target = nullptr;
        }
        if (!target) {
            target = FindNearestRowTarget(world, row, x - 20.0f, 1200.0f, true);
        }
        targetX_ = (g_pendingBullet.active && g_pendingBullet.targetX > x)
                       ? g_pendingBullet.targetX
                       : (target ? target->x : (x + 420.0f));
        const float dist = std::max(90.0f, targetX_ - startX_);
        flightFrames_ = std::clamp(30.0f + (dist / 1000.0f) * 45.0f, 28.0f, 75.0f);
        SpriteAnimSystem::SetBulletVisualTransform(id, 45.0f * kDegToRad, 1.0f, 1.0f);
    }

    void OnStep(BattleWorld& world) override {
        if (world.IsPaused() || !alive) return;
        ApplyFruitTartBonusIfEligible(world, *this);
        ++timer;
        const float gmlAngle = -45.0f - 5.0f * static_cast<float>(timer);
        SpriteAnimSystem::SetBulletVisualTransform(id, -gmlAngle * kDegToRad, 1.0f, 1.0f);

        // Track live enemy horizontally if still alive and targetable
        if (EnemyBase* live = world.FindEnemy(targetId_)) {
            if (live->alive && live->hp > 0.0f && CanHitThrow(world, *live)) {
                targetX_ = std::max(startX_ + 20.0f, live->x);
                row = std::clamp(live->gridRow, 0, std::max(0, world.GetRows() - 1));
            }
        }

        const float t = static_cast<float>(timer) / flightFrames_;
        x = startX_ + (targetX_ - startX_) * t;
        const WorldPos rowPos = world.GridToWorld(0, row);
        const float impactBaseY = rowPos.y - 45.0f;
        const float linearY = startY_ + (impactBaseY - startY_) * std::min(t, 1.0f);
        const float arc = 4.0f * 120.0f * std::min(t, 1.0f) * (1.0f - std::min(t, 1.0f));
        y = linearY - arc;

        EnemyBase* directHit = nullptr;
        for (const auto& up : world.GetEnemies()) {
            EnemyBase* e = up.get();
            if (!e || !e->alive || e->hp <= 0.0f) continue;
            if (e->gridRow != row || !CanHitThrow(world, *e)) continue;
            if (std::fabs(e->x - x) <= 46.0f) {
                if (!directHit || e->x < directHit->x) {
                    directHit = e;
                }
            }
        }

        if (directHit || t >= 1.0f) {
            float impactX = x;
            float impactY = rowPos.y;
            EntityId directId = kInvalidEntityId;
            if (directHit) {
                directId = directHit->id;
                impactX = directHit->x;
                impactY = directHit->y;
                directHit->OnTakeDamage(world, damage, DamageType::Lobbed);
            }
            const float splashDmg = damage * 0.25f;
            for (const auto& up : world.GetEnemies()) {
                EnemyBase* e = up.get();
                if (!e || !e->alive || e->hp <= 0.0f || e->id == directId) continue;
                if (std::abs(e->gridRow - row) > 1 || !CanHitThrow(world, *e)) continue;
                const float dx = e->x - impactX;
                const float dy = e->y - impactY;
                if (std::sqrt(dx * dx + dy * dy) < 200.0f) {
                    e->OnTakeDamage(world, splashDmg, DamageType::Lobbed);
                }
            }
            BattleEventBus::Instance().EmitVfx(
                isLizard_ ? "spr_roast_lizard_pult_bullet_effect"
                          : "spr_sugar_ball_pult_bullet_effect",
                impactX, impactY, 1.6f, isLizard_ ? 20 : 24);
            BattleEventBus::Instance().EmitSfx("snd_egg_bullet", 0.65f);
            alive = false;
        }
    }

private:
    bool isLizard_ = false;
    int shape_ = 0;
    int targetRow_ = 0;
    EntityId targetId_ = kInvalidEntityId;
    float startX_ = 0.0f;
    float startY_ = 0.0f;
    float targetX_ = 0.0f;
    float flightFrames_ = 45.0f;
};

// 13. Pizza Oven Column-9 Hovering Buzzsaw Bullet (15x flight charge >200px from target_x, zero hit SFX)
class PizzaBuzzsawBullet : public BulletBase {
public:
    void OnCreate(BattleWorld& world) override {
        collidesEnemy = false;
        usesAtkBonus = false;
        targetType = TargetFeature::Air;
        damageType = DamageType::Pierce;
        moveSpeed = 8.0f;
        vx = 8.0f;
        vy = 0.0f;
        const int sh = g_pendingBullet.active ? g_pendingBullet.shape : 0;
        spriteName = ShapeSuffixSprite("spr_pizza_oven_bullet", sh, 2);
        targetId_ = g_pendingBullet.active ? g_pendingBullet.targetEnemyId : kInvalidEntityId;
        const int col9 = std::min(8, std::max(0, world.GetCols() - 1));
        targetX_ = (g_pendingBullet.active && g_pendingBullet.targetX > 0.0f)
                       ? g_pendingBullet.targetX
                       : (world.GridToWorld(col9, row).x + 60.0f);
    }

    void OnStep(BattleWorld& world) override {
        if (world.IsPaused() || !alive) return;
        if (!hovering_) {
            x += moveSpeed;
            // Upstream obj_pizzaoven_bullet/Step_0.gml: >200px before target_x, deal 15x atk once per enemy (silent).
            if (targetX_ - x > 200.0f) {
                for (const auto& up : world.GetEnemies()) {
                    EnemyBase* e = up.get();
                    if (!e || !e->alive || e->hp <= 0.0f) continue;
                    if (e->gridRow != row || !CanHitAirAndGround(world, *e)) continue;
                    if (chargeHitIds_.count(e->id) != 0) continue;
                    if (std::fabs(e->x - x) <= 56.0f) {
                        chargeHitIds_.insert(e->id);
                        e->OnTakeDamage(world, damage * 15.0f, DamageType::Pierce);
                    }
                }
            }
            if (x >= targetX_) {
                hovering_ = true;
                timer = 0;
            }
        } else {
            if (targetId_ != kInvalidEntityId) {
                if (EnemyBase* tracked = world.FindEnemy(targetId_)) {
                    if (tracked->alive && tracked->hp > 0.0f &&
                        CanHitAirAndGround(world, *tracked) && x > tracked->x) {
                        x -= 8.0f;
                    }
                }
            }
            ++timer;
            // Silent 0.2s (12-frame) buzzsaw ticks for 3s (180 frames); zero hit SFX per v2.4.1.
            if (timer <= 180 && (timer % 12 == 1)) {
                for (const auto& up : world.GetEnemies()) {
                    EnemyBase* e = up.get();
                    if (!e || !e->alive || e->hp <= 0.0f || e->gridRow != row) continue;
                    if (!CanHitAirAndGround(world, *e)) continue;
                    if (std::fabs(e->x - x) <= 56.0f) {
                        e->OnTakeDamage(world, damage, DamageType::Pierce);
                    }
                }
            }
            if (timer > 190) {
                alive = false;
            }
        }
        if (IsOutOfBounds()) {
            alive = false;
        }
    }

private:
    bool hovering_ = false;
    float targetX_ = 1600.0f;
    EntityId targetId_ = kInvalidEntityId;
    std::unordered_set<EntityId> chargeHitIds_;
};

// 14. Cactus Sashimi Lane-Shifting Spine Bullet (forward 3-lane & rearward)
class CactusSpineBullet : public BulletBase {
public:
    void OnCreate(BattleWorld& /*world*/) override {
        collidesEnemy = true;
        collidesObstacle = true;
        collidesBrazier = true;
        collidesBounce = true;
        damageType = DamageType::Normal;
        const int sh = g_pendingBullet.active ? g_pendingBullet.shape : 0;
        spriteName = ShapeSuffixSprite("spr_cactus_sashimi_bullet", sh, 2);
        vx = g_pendingBullet.active ? g_pendingBullet.vx : 8.0f;
        vy = 0.0f;
        moveSpeed = std::fabs(vx);
        targetRow_ = (g_pendingBullet.active && g_pendingBullet.targetRow >= 0)
                         ? g_pendingBullet.targetRow
                         : row;
        SpriteAnimSystem::SetBulletVisualTransform(
            id, (vx < 0.0f) ? kPi : 0.0f, 1.0f, 1.0f);
    }

    void OnUpdateMovement(BattleWorld& world) override {
        const int clampedRow = std::clamp(targetRow_, 0, std::max(0, world.GetRows() - 1));
        const float destY = world.GridToWorld(0, clampedRow).y - 53.0f;
        const float dy = (destY - y) * 0.18f;
        x += vx;
        y += dy;
        if (std::fabs(y - destY) < 30.0f) {
            row = clampedRow;
        }
        SpriteAnimSystem::SetBulletVisualTransform(id, std::atan2(dy, vx), 1.0f, 1.0f);
    }

    void OnStep(BattleWorld& world) override {
        BulletBase::OnStep(world);
    }

    void OnHitEnemy(BattleWorld& world, EnemyBase& enemy) override {
        BulletBase::OnHitEnemy(world, enemy);
        BattleEventBus::Instance().EmitVfx(
            burnt > 0 ? "spr_fire_bullet_effect" : "spr_cactus_sashimi_bullet_effect",
            x, y, 1.5f, burnt > 0 ? 25 : 16);
        BattleEventBus::Instance().EmitSfx(
            damageType == DamageType::Fire ? "snd_fire_hit" : "snd_hit1", 0.55f);
    }

private:
    int targetRow_ = 0;
};

// ===========================================================================
// 31 Phase 4 Slice-B Card Implementations
// ===========================================================================

// 1. oden_pot (关东煮喷锅 / 福袋关东煮喷锅 / 海鲜关东煮喷锅)
class OdenPotCard : public CardBase {
public:
    void OnCreate(BattleWorld& world) override {
        CardBase::OnCreate(world);
        if (world.GetTimeFeature() == LevelTimeFeature::Daytime &&
            awakeBuffTimer <= 0 && shape < 1) {
            state = CardState::Sleep;
        }
        UpdateVisual();
    }

    void OnStep(BattleWorld& world) override {
        if (world.IsPaused()) return;
        const bool canAct = StepCardStatusAndCheckCanAct(*this, world);
        if (!alive) return;
        UpdateVisual();
        if (!canAct) {
            if (state == CardState::Sleep || state == CardState::Awake) {
                attackTimer = 0;
                sprayed_ = false;
            }
            return;
        }
        if (!HasTargetInCross(world)) {
            attackTimer = 0;
            sprayed_ = false;
            state = CardState::Idle;
            return;
        }
        const int effFlash = isSlowdown ? 10 : 5;
        const int windup = 12 * effFlash;
        const int curCycle = std::max(windup + 1, cycle > 0 ? cycle : 120);
        if (attackTimer < curCycle - windup) {
            ++attackTimer;
            sprayed_ = false;
            state = CardState::Idle;
        } else if (attackTimer < curCycle) {
            ++attackTimer;
            state = CardState::Attack;
            if (!sprayed_ && attackTimer >= curCycle - 9 * effFlash) {
                sprayed_ = true;
                OnAttack(world);
            }
        } else {
            if (!sprayed_) {
                OnAttack(world);
            }
            attackTimer = 0;
            sprayed_ = false;
            state = CardState::Idle;
        }
    }

    void OnAttack(BattleWorld& world) override {
        if (!HasTargetInCross(world)) return;

        PendingBulletInit cfg{};
        cfg.shape = shape;
        cfg.startCol = gridCol;
        const float dmg = (atk > 0.0f) ? atk : 25.0f;
        if (shape < 2) {
            // Upstream obj_oden_pot/Other_11.gml: horiz (x + 50, drawY - 75), vert (x, drawY - 75).
            SpawnConfiguredBullet(world, "p4b_bullet_oden_horiz",
                                  x + 50.0f, y - 53.0f, gridRow, dmg, DamageType::Pierce, cfg);
            SpawnConfiguredBullet(world, "p4b_bullet_oden_vert",
                                  x, y - 53.0f, gridRow, dmg, DamageType::Pierce, cfg);
        } else {
            // Shape 2 settles its cross-shaped AoE (vertical 100px band + horizontal +-10 cols) immediately.
            bool hitAny = false;
            for (const auto& up : world.GetEnemies()) {
                EnemyBase* e = up.get();
                if (!e || !e->alive || e->hp <= 0.0f) continue;
                if (!CanHitNormal(world, *e)) continue;
                const bool inCross =
                    std::fabs(e->x - x) <= 100.0f ||
                    (e->gridRow == gridRow && std::fabs(e->x - x) <= 10.0f * kGridCellSizeX);
                if (inCross) {
                    e->OnTakeDamage(world, dmg, DamageType::Pierce);
                    hitAny = true;
                }
            }
            if (hitAny) {
                BattleEventBus::Instance().EmitSfx("snd_hit3", 0.50f);
            }
            SpawnConfiguredBullet(world, "p4b_bullet_oden_cross",
                                  x, y - 23.0f, gridRow, dmg, DamageType::Pierce, cfg);
        }
        BattleEventBus::Instance().EmitSfx("snd_coffee_pot_attack", 0.65f);
    }

private:
    bool HasTargetInCross(BattleWorld& world) const {
        for (const auto& up : world.GetEnemies()) {
            const EnemyBase* e = up.get();
            if (!e || !e->alive || e->hp <= 0.0f) continue;
            if (!CanHitNormal(world, *e)) continue;
            if (shape < 2) {
                const float dx = e->x - x;
                if ((e->gridRow == gridRow && dx >= -30.0f && dx <= 4.5f * kGridCellSizeX) ||
                    (std::abs(e->gridRow - gridRow) <= 4 && std::fabs(dx) <= 100.0f)) {
                    return true;
                }
            } else {
                const bool inCross =
                    std::fabs(e->x - x) <= 100.0f ||
                    (e->gridRow == gridRow && std::fabs(e->x - x) <= 10.0f * kGridCellSizeX);
                if (inCross) {
                    return true;
                }
            }
        }
        return false;
    }

    void UpdateVisual() {
        if (state == CardState::Sleep || state == CardState::Awake) {
            spriteName = "spr_oden_pot_sleep";
        } else {
            spriteName = ShapeSuffixSprite("spr_oden_pot", shape, 2);
        }
    }

    bool sprayed_ = false;
};

// 2. cotton_candy (棉花糖 / 草莓棉花糖 / 彩虹棉花糖)
class CottonCandyCard : public CardBase {
public:
    void OnCreate(BattleWorld& world) override {
        CardBase::OnCreate(world);
        // Remove older duplicate cotton_candy on same cell and occupy Base carrier layer
        for (const auto& up : world.GetCards()) {
            CardBase* other = up.get();
            if (other && other->alive && other->id != id && other->cardId == "cotton_candy" &&
                other->gridCol == gridCol && other->gridRow == gridRow) {
                other->alive = false;
            }
        }
        RelocateCardLayer(world, *this, CardLayer::Base);
        spriteName = TieredDamageSprite("spr_cotton_candy", shape, 2, hp, maxHp);
    }

    void OnDamaged(BattleWorld& world, float damage) override {
        CardBase::OnDamaged(world, damage);
        spriteName = TieredDamageSprite("spr_cotton_candy", shape, 2, hp, maxHp);
    }

    void OnStep(BattleWorld& world) override {
        if (world.IsPaused()) return;
        CardBase::OnStep(world);
        if (!alive) return;
        spriteName = TieredDamageSprite("spr_cotton_candy", shape, 2, hp, maxHp);
    }
};

// 3. dragon_fruit (火龙果 / 炎阳火龙果 / 九天皓日火龙果)
class DragonFruitCard : public CardBase {
public:
    void OnCreate(BattleWorld& world) override {
        CardBase::OnCreate(world);
        spriteName = ShapeSuffixSprite("spr_dragon_fruit", shape, 2);
    }

    void OnStep(BattleWorld& world) override {
        if (world.IsPaused()) return;
        const bool canAct = StepCardStatusAndCheckCanAct(*this, world);
        if (!alive) return;
        if (!isFrozen && !isMedusaStatue) {
            ++lifeTimer_;
            if (lifeTimer_ > 13 * 60) {
                alive = false;
                return;
            }
        }
        if (!canAct) return;
        const int effFlash = isSlowdown ? 10 : 5;
        const int windup = 17 * effFlash;
        const int curCycle = std::max(windup + 1, cycle > 0 ? cycle : 120);
        if (attackTimer < curCycle - windup) {
            ++attackTimer;
            pulsed_ = false;
            state = CardState::Idle;
        } else if (attackTimer < curCycle) {
            ++attackTimer;
            state = CardState::Attack;
            if (!pulsed_ && attackTimer >= curCycle - 8 * effFlash) {
                pulsed_ = true;
                OnAttack(world);
            }
        } else {
            if (!pulsed_) {
                OnAttack(world);
            }
            attackTimer = 0;
            pulsed_ = false;
            state = CardState::Idle;
        }
    }

    void OnAttack(BattleWorld& world) override {
        PendingBulletInit cfg{};
        cfg.shape = shape;
        const float tickDmg = std::max(1.0f, atk / 20.0f);
        SpawnConfiguredBullet(world, "p4b_bullet_dragon_burn",
                              x, y, gridRow, tickDmg, DamageType::Fire, cfg);
        const int rad = (shape >= 2) ? 2 : 1;
        for (int dr = -rad; dr <= rad; ++dr) {
            for (int dc = -rad; dc <= rad; ++dc) {
                const int c = gridCol + dc;
                const int r = gridRow + dr;
                if (world.IsInsideGrid(c, r)) {
                    const WorldPos p = world.GridToWorld(c, r);
                    BattleEventBus::Instance().EmitVfx("spr_burn_effect", p.x, p.y, 1.6f, 70);
                }
            }
        }
        BattleEventBus::Instance().EmitSfx("snd_fire_hit", 0.70f);
    }

private:
    int lifeTimer_ = 0;
    bool pulsed_ = false;
};

// 4. durian (榴莲 / 雪山榴莲 / 冰河世纪榴莲)
class DurianCard : public CardBase {
public:
    void OnCreate(BattleWorld& world) override {
        CardBase::OnCreate(world);
        spriteName = ShapeSuffixSprite("spr_durian", shape, 2);
        // Upstream Create_0.gml: cards.json cycle is max_time (600f+), while pulse cycle = 60f!
        maxLifeFrames_ = (originCycle >= 180) ? originCycle : 600;
        originCycle = 60;
        cycle = 60;
        attackTimer = 40;
    }

    void OnStep(BattleWorld& world) override {
        if (world.IsPaused()) return;
        const bool canAct = StepCardStatusAndCheckCanAct(*this, world);
        if (!alive) return;
        if (!isFrozen && !isMedusaStatue) {
            ++lifeTimer_;
            if (lifeTimer_ > maxLifeFrames_) {
                alive = false;
                return;
            }
        }
        if (!canAct) return;
        const int effFlash = isSlowdown ? 10 : 5;
        const int windup = 11 * effFlash;
        const int curCycle = std::max(windup + 1, cycle > 0 ? cycle : 60);
        if (attackTimer < curCycle - windup) {
            ++attackTimer;
            pulsed_ = false;
            state = CardState::Idle;
        } else if (attackTimer < curCycle) {
            ++attackTimer;
            state = CardState::Attack;
            if (!pulsed_ && attackTimer >= curCycle - 8 * effFlash) {
                pulsed_ = true;
                OnAttack(world);
            }
        } else {
            if (!pulsed_) {
                OnAttack(world);
            }
            attackTimer = 0;
            pulsed_ = false;
            state = CardState::Idle;
        }
    }

    void OnAttack(BattleWorld& world) override {
        PendingBulletInit cfg{};
        cfg.shape = shape;
        SpawnConfiguredBullet(world, "p4b_bullet_durian_spike",
                              x, y, gridRow, atk > 0.0f ? atk : 50.0f, DamageType::Pierce, cfg);
        const int rad = (shape >= 2) ? 2 : 1;
        for (int dr = -rad; dr <= rad; ++dr) {
            for (int dc = -rad; dc <= rad; ++dc) {
                const int c = gridCol + dc;
                const int r = gridRow + dr;
                if (world.IsInsideGrid(c, r)) {
                    const WorldPos p = world.GridToWorld(c, r);
                    BattleEventBus::Instance().EmitVfx("spr_durian_effect", p.x, p.y, 1.6f, 90);
                }
            }
        }
    }

private:
    int maxLifeFrames_ = 600;
    int lifeTimer_ = 0;
    bool pulsed_ = false;
};

// 5. pineapple_explosive_bread (菠萝爆炸面包 / 独角菠萝面包 / 皇冠菠萝面包)
class PineappleExplosiveBreadCard : public CardBase {
public:
    void OnCreate(BattleWorld& world) override {
        CardBase::OnCreate(world);
        spriteName = TieredDamageSprite("spr_pineapple_explosive_bread", shape, 2, hp, maxHp);
    }

    void OnStep(BattleWorld& world) override {
        if (world.IsPaused()) return;
        spriteName = TieredDamageSprite("spr_pineapple_explosive_bread", shape, 2, hp, maxHp);
        CardBase::OnStep(world);
    }

    void OnDamaged(BattleWorld& world, float damage) override {
        CardBase::OnDamaged(world, damage);
        spriteName = TieredDamageSprite("spr_pineapple_explosive_bread", shape, 2, hp, maxHp);
        if (hp <= 0.0f && !exploded_) {
            TriggerExplosion(world);
        }
    }

    void OnDestroy(BattleWorld& world) override {
        if (!exploded_) {
            TriggerExplosion(world);
        }
    }

private:
    void TriggerExplosion(BattleWorld& world) {
        exploded_ = true;
        const BombRect rects[1] = {
            shape >= 2 ? BombRect{320.0f, 2} : BombRect{200.0f, 1}};
        const float dmg = (atk > 0.0f) ? atk : 900.0f;
        for (const auto& up : world.GetEnemies()) {
            EnemyBase* e = up.get();
            if (!e || !e->alive || e->hp <= 0.0f) {
                continue;
            }
            if (BombInBlast(*e, x, gridRow, rects, 1)) {
                BombHitEnemy(world, *e, dmg);
            }
        }
        const int s = std::clamp(shape, 0, 2);
        const std::string vfx = "spr_pineapple_explosive_bread_" + std::to_string(s) + "_explosion";
        BattleEventBus::Instance().EmitVfx(vfx, x, y, (shape >= 2) ? 2.2f : 1.8f, 35);
        BattleEventBus::Instance().EmitSfx("snd_coke_bomb_explode", 0.90f);
    }

    bool exploded_ = false;
};

// 6. ice_cream (冰激凌 / 果蔬冰激凌 / 极寒冰沙)
class IceCreamCard : public CardBase {
public:
    void OnCreate(BattleWorld& world) override {
        CardBase::OnCreate(world);
        spriteName = ShapeSuffixSprite("spr_ice_cream", shape, 2);
        RelocateCardLayer(world, *this, CardLayer::Floating);
        originCycle = 0;
        cycle = 0;
    }

    void OnStep(BattleWorld& world) override {
        if (world.IsPaused()) return;
        // Upstream Step_2.gml: ice_cream is immune to freeze/chill
        iceTimer = 0;
        isSlowdown = false;
        frozenTimer = 0;
        isFrozen = false;
        CardBase::OnStep(world);
        if (!alive) return;

        ++animTicks_;
        if (animTicks_ == 1) {
            ApplyCooldownAndCleanse(world);
        }
        const int maxTicks = (shape >= 2) ? 125 : 80;
        if (animTicks_ >= maxTicks) {
            alive = false;
        }
    }

private:
    void ApplyCooldownAndCleanse(BattleWorld& world) {
        int refreshed = 0;
        CardBase* nearestAdj = nullptr;
        for (const auto& up : world.GetCards()) {
            CardBase* c = up.get();
            if (!c || !c->alive || c->id == id) continue;
            if (c->cardId == "ice_cream" || c->cardId == "magic_chicken") continue;
            const int dr = std::abs(c->gridRow - gridRow);
            const int dc = std::abs(c->gridCol - gridCol);
            if (dr + dc == 1 && nearestAdj == nullptr) {
                nearestAdj = c;
            }
            const bool match = (shape == 0 && dr == 0 && dc == 0) ||
                               (shape == 1 && dr <= 1 && dc <= 1) ||
                               (shape >= 2);
            if (match) {
                RefreshCard(*c);
                ++refreshed;
            }
        }
        if (shape == 0 && refreshed == 0 && nearestAdj != nullptr) {
            RefreshCard(*nearestAdj);
        }
        BattleEventBus::Instance().EmitSfx("snd_mouse_unfreeze", 0.80f);
    }

    static void RefreshCard(CardBase& c) {
        c.iceTimer = 0;
        c.isSlowdown = false;
        c.frozenTimer = 0;
        c.isFrozen = false;
        c.medusaStatueTimer = 0;
        c.isMedusaStatue = false;
        c.awakeBuffTimer = std::max(c.awakeBuffTimer, 600);
        if (c.originCycle > 0) {
            c.cycle = c.originCycle;
            c.attackTimer = std::max(c.attackTimer, c.cycle - 1);
        }
        c.flashValue = 130.0f;
        BattleEventBus::Instance().EmitVfx("spr_card_heal_effect", c.x, c.y, 1.6f, 50);
    }

    int animTicks_ = 0;
};

// 7. lightning_baguette (雷电长棍面包 / 节能面包 / 负离子面包)
class LightningBaguetteCard : public CardBase {
public:
    void OnCreate(BattleWorld& world) override {
        CardBase::OnCreate(world);
        spriteName = ShapeSuffixSprite("spr_lightning_baguette", shape, 2);
        originCycle = (cycle > 0) ? cycle : 600;
    }

    void OnStep(BattleWorld& world) override {
        if (world.IsPaused()) return;
        if (!StepCardStatusAndCheckCanAct(*this, world)) return;

        // Pair with closest lower lightning_baguette in the same column
        CardBase* partner = FindLowerColumnPartner(world);
        if (!partner) {
            if (!IsLowerPoleOfUpperPair(world)) {
                attackTimer = 0;
                arcFired_ = false;
                state = CardState::Idle;
            }
            return;
        }
        if (partner->isFrozen || partner->isMedusaStatue || partner->state == CardState::Sleep) {
            return;
        }

        const int effFlash = isSlowdown ? 10 : 5;
        const int windup = 6 * effFlash;
        const int period = std::max(windup + 1, cycle > 0 ? cycle : 600);
        if (attackTimer < period - windup) {
            ++attackTimer;
            arcFired_ = false;
            state = CardState::Idle;
            partner->attackTimer = attackTimer;
            partner->state = CardState::Idle;
        } else if (attackTimer < period) {
            ++attackTimer;
            state = CardState::Attack;
            partner->attackTimer = attackTimer;
            partner->state = CardState::Attack;
            if (!arcFired_ && attackTimer >= period - 20) {
                arcFired_ = true;
                DischargeArc(world, *partner);
            }
        } else {
            if (!arcFired_) {
                DischargeArc(world, *partner);
            }
            if (shape >= 2) {
                DischargeArc(world, *partner);
            }
            attackTimer = 0;
            arcFired_ = false;
            state = CardState::Idle;
            partner->attackTimer = 0;
            partner->state = CardState::Idle;
        }
    }

    void OnDestroy(BattleWorld& world) override {
        if (CardBase* partner = FindLowerColumnPartner(world)) {
            partner->attackTimer = 0;
            partner->state = CardState::Idle;
        }
    }

private:
    bool IsLowerPoleOfUpperPair(BattleWorld& world) const {
        int aboveCount = 0;
        for (const auto& up : world.GetCards()) {
            const CardBase* c = up.get();
            if (c && c->alive && c->cardId == "lightning_baguette" &&
                c->gridCol == gridCol && c->gridRow < gridRow) {
                ++aboveCount;
            }
        }
        return (aboveCount % 2) == 1;
    }

    CardBase* FindLowerColumnPartner(BattleWorld& world) const {
        if (IsLowerPoleOfUpperPair(world)) {
            return nullptr;
        }
        CardBase* best = nullptr;
        for (const auto& up : world.GetCards()) {
            CardBase* c = up.get();
            if (!c || !c->alive || c->id == id || c->cardId != "lightning_baguette") continue;
            if (c->gridCol != gridCol) continue;
            if (c->gridRow > gridRow) {
                if (!best || c->gridRow < best->gridRow) {
                    best = c;
                }
            }
        }
        return best;
    }

    void DischargeArc(BattleWorld& world, const CardBase& partner) {
        const float dmg = (atk > 0.0f) ? atk : 900.0f;
        for (const auto& up : world.GetEnemies()) {
            EnemyBase* e = up.get();
            if (!e || !e->alive || e->hp <= 0.0f) continue;
            if (std::fabs(e->x - x) <= 100.0f &&
                e->gridRow >= gridRow && e->gridRow <= partner.gridRow) {
                BombHitEnemy(world, *e, dmg);
            }
        }
        for (int r = gridRow; r < partner.gridRow; ++r) {
            const float vy = y + kGridCellSizeY * (static_cast<float>(r - gridRow) + 0.5f);
            BattleEventBus::Instance().EmitVfx("spr_lightning_baguette_thunder", x, vy, 1.8f, 15);
        }
        flashValue = 160.0f;
        BattleEventBus::Instance().EmitSfx("snd_mouse_explode", 0.75f);
    }

    bool arcFired_ = false;
};

// 8. bull_firework (金牛烟花 / 迷幻金牛烟花 / 璀璨金牛烟花)
class BullFireworkCard : public CardBase {
public:
    void OnCreate(BattleWorld& world) override {
        CardBase::OnCreate(world);
        spriteName = ShapeSuffixSprite("spr_bull_firework", shape, 2);
        invincible = true;
        if (shape >= 1) {
            atk *= 1.3f; // Upstream Create_0.gml: if shape >= 1 atk *= 1.3
        }
        originCycle = 0;
        cycle = 0;
        fuse_ = 50;
    }

    void OnStep(BattleWorld& world) override {
        if (world.IsPaused()) return;
        CardBase::OnStep(world);
        if (!alive) return;

        // Shape >= 2 spawns the reverse bull from grid col 10 on its first charging tick
        // (upstream obj_bull_firework/Step_0.gml: attack_timer == 1 && shape >= 2).
        if (!spawnedRightBull_ && shape >= 2) {
            spawnedRightBull_ = true;
            const WorldPos rightPos = world.GridToWorld(10, gridRow);
            world.SpawnExtraRowGuard(gridRow, rightPos.x, -8.0f,
                                     "spr_bull_firework_bullet_2");
        }

        --fuse_;
        if (fuse_ <= 0) {
            // Upstream obj_bull_firework/Destroy_0.gml: launch from grid col -1,
            // move speed 8 (4 on shape >= 2), sprite suffix by shape.
            const WorldPos leftPos = world.GridToWorld(-1, gridRow);
            world.SpawnExtraRowGuard(gridRow, leftPos.x, (shape >= 2) ? 4.0f : 8.0f,
                                     ShapeSuffixSprite("spr_bull_firework_bullet", shape, 2));

            BattleEventBus::Instance().EmitVfx(
                ShapeSuffixSprite("spr_bull_firework_effect", shape, 2), x, y, 1.9f, 30);
            BattleEventBus::Instance().EmitSfx("snd_coke_bomb_explode", 0.90f);
            alive = false;
        }
    }

private:
    int fuse_ = 50;
    bool spawnedRightBull_ = false;
};

// 9. magic_chicken (幻幻鸡 - copies previously placed card!)
class MagicChickenCard : public CardBase {
public:
    void OnCreate(BattleWorld& world) override {
        CardBase::OnCreate(world);
        spriteName = "spr_magic_chicken";
        originCycle = 0;
        cycle = 0;
        // Upstream Create_0.gml: plant_type = "coffee" -> resides in CardLayer::Floating
        // so it renders in front of and never blocks the transformed target card.
        RelocateCardLayer(world, *this, CardLayer::Floating);
        ResolveMimicTarget(world);
    }

    void OnStep(BattleWorld& world) override {
        if (world.IsPaused()) return;
        // Upstream Step_2.gml: immune to chill/freeze while transforming
        iceTimer = 0;
        isSlowdown = false;
        frozenTimer = 0;
        isFrozen = false;
        CardBase::OnStep(world);
        if (!alive) return;

        const int effFlash = isSlowdown ? 10 : 5;
        ++transformTicks_;
        // Upstream Step_0.gml:13: spawn target card at 15 * current_flash_speed - 1 (tick 74),
        // then continue playing frames 15..28 smoke dissipation until 29 * current_flash_speed - 1 (tick 144).
        if (!spawnedTarget_ && transformTicks_ == 15 * effFlash - 1) {
            spawnedTarget_ = true;
            if (GridCell* cell = world.GetCellMutable(gridCol, gridRow)) {
                const int lIdx = static_cast<int>(layer);
                if (cell->cardLayers[lIdx] == id) {
                    cell->cardLayers[lIdx] = kInvalidEntityId;
                }
            }
            layer = CardLayer::Floating;
            depth = -(static_cast<float>(gridRow) * 45.0f) -
                    static_cast<float>(CardLayer::Floating) * 2.0f;
            if (const CardDef* def = world.FindCardDef(targetCardId_)) {
                // If mimicking an upgrade card onto an empty cell, seed its base targetCard first
                // so SpawnCardDirect's CanPlaceCard upgrade gate succeeds cleanly.
                const CardShapeStats& shapeDef = def->GetShape(targetShape_);
                if (!shapeDef.targetCard.empty() && shapeDef.targetCard != "none" &&
                    !world.CanPlaceCard(targetCardId_, gridCol, gridRow, targetShape_)) {
                    world.SpawnCardDirect(shapeDef.targetCard, gridCol, gridRow, 0, targetStar_, 0);
                }
                world.SpawnCardDirect(targetCardId_, gridCol, gridRow,
                                      targetShape_, targetStar_, targetSkill_);
            }
        }
        if (transformTicks_ > 29 * effFlash - 1) {
            if (GridCell* cell = world.GetCellMutable(gridCol, gridRow)) {
                const int lIdx = static_cast<int>(layer);
                if (cell->cardLayers[lIdx] == id) {
                    cell->cardLayers[lIdx] = kInvalidEntityId;
                }
            }
            alive = false;
        }
    }

    void OnDestroy(BattleWorld& world) override {
        if (GridCell* cell = world.GetCellMutable(gridCol, gridRow)) {
            const int lIdx = static_cast<int>(layer);
            if (cell->cardLayers[lIdx] == id) {
                cell->cardLayers[lIdx] = kInvalidEntityId;
            }
        }
    }

private:
    static bool IsMimicIgnored(const std::string& cid) {
        return cid.empty() || cid == "magic_chicken" || cid == "ice_cream" || cid == "player";
    }

    void ResolveMimicTarget(BattleWorld& world) {
        // 0. Authoritative per-battle prev_place_id tracked by BattleWorld / SpriteAnimSystem.
        const std::string prevId = SpriteAnimSystem::GetBattlePrevPlacedCardId(world);
        if (!IsMimicIgnored(prevId)) {
            targetCardId_ = prevId;
            int bestElapsed = 999999;
            const CardSlotSelection* matchedSlot = nullptr;
            for (const auto& s : world.GetSlots()) {
                if (s.cardId != prevId) continue;
                const int maxCd = std::max(s.maxCooldown, s.cooldownRemaining);
                const int elapsed = (s.cooldownRemaining > 0) ? (maxCd - s.cooldownRemaining) : 999998;
                if (!matchedSlot || elapsed < bestElapsed) {
                    bestElapsed = elapsed;
                    matchedSlot = &s;
                }
            }
            if (matchedSlot != nullptr) {
                targetShape_ = matchedSlot->shape;
                targetStar_ = matchedSlot->star;
                targetSkill_ = matchedSlot->skill;
                return;
            }
            const CardBase* matchedCard = nullptr;
            for (const auto& up : world.GetCards()) {
                const CardBase* c = up.get();
                if (!c || !c->alive || c->id == id || c->cardId != prevId) continue;
                if (!matchedCard || c->id > matchedCard->id) {
                    matchedCard = c;
                }
            }
            if (matchedCard != nullptr) {
                targetShape_ = matchedCard->shape;
                targetStar_ = matchedCard->star;
                targetSkill_ = matchedCard->skill;
            }
            return;
        }

        // 1. Check most recently allocated alive battlefield card (c->id < this->id)
        const CardBase* newestBoardCard = nullptr;
        for (const auto& up : world.GetCards()) {
            const CardBase* c = up.get();
            if (!c || !c->alive || c->id == id || IsMimicIgnored(c->cardId)) continue;
            if (c->id < id && (!newestBoardCard || c->id > newestBoardCard->id)) {
                newestBoardCard = c;
            }
        }

        // 2. Check seed bank slots for most recently placed cooling slot (minimum elapsed cooldown).
        //    This also captures instant/consumed cards (bombs, sea_salt, coffee_grounds) that already
        //    detonated and left the board!
        int minElapsed = 999999;
        const CardSlotSelection* newestCoolingSlot = nullptr;
        for (const auto& s : world.GetSlots()) {
            if (IsMimicIgnored(s.cardId)) continue;
            if (s.cooldownRemaining > 0) {
                const int maxCd = std::max(s.maxCooldown, s.cooldownRemaining);
                const int elapsed = maxCd - s.cooldownRemaining;
                if (elapsed < minElapsed) {
                    minElapsed = elapsed;
                    newestCoolingSlot = &s;
                }
            }
        }

        if (newestCoolingSlot != nullptr) {
            targetCardId_ = newestCoolingSlot->cardId;
            targetShape_ = newestCoolingSlot->shape;
            targetStar_ = newestCoolingSlot->star;
            targetSkill_ = newestCoolingSlot->skill;
            return;
        }

        if (newestBoardCard != nullptr) {
            targetCardId_ = newestBoardCard->cardId;
            targetShape_ = newestBoardCard->shape;
            targetStar_ = newestBoardCard->star;
            targetSkill_ = newestBoardCard->skill;
            return;
        }

        // 3. Fallback to first eligible deck slot or registered starter card
        for (const auto& s : world.GetSlots()) {
            if (!IsMimicIgnored(s.cardId)) {
                targetCardId_ = s.cardId;
                targetShape_ = s.shape;
                targetStar_ = s.star;
                targetSkill_ = s.skill;
                return;
            }
        }
        if (world.FindCardDef("xiao_long_bao") != nullptr) {
            targetCardId_ = "xiao_long_bao";
        } else if (world.FindCardDef("small_fire") != nullptr) {
            targetCardId_ = "small_fire";
        }
    }

    std::string targetCardId_;
    int targetShape_ = 0;
    int targetStar_ = 0;
    int targetSkill_ = 0;
    int transformTicks_ = 0;
    bool spawnedTarget_ = false;
};

// 10. xinjiang_fried_noodles (新疆炒面 / 刀削拉面 / 真刀削拉面)
class XinjiangFriedNoodlesCard : public CardBase {
public:
    void OnCreate(BattleWorld& world) override {
        CardBase::OnCreate(world);
        spriteName = ShapeSuffixSprite("spr_xinjiang_fried_noodles", shape, 2);
    }

    void OnStep(BattleWorld& world) override {
        if (world.IsPaused()) return;
        if (!StepCardStatusAndCheckCanAct(*this, world)) return;

        const float reach = ((shape >= 2) ? 4.5f : 3.5f) * kGridCellSizeX + 20.0f;
        bool hasEnemy = false;
        for (const auto& up : world.GetEnemies()) {
            const EnemyBase* e = up.get();
            if (!e || !e->alive || e->hp <= 0.0f || e->gridRow != gridRow) continue;
            if (!CanHitNormal(world, *e)) continue;
            const float dx = e->x - x;
            if (dx > -15.0f && dx <= reach) {
                hasEnemy = true;
                break;
            }
        }
        if (!hasEnemy) {
            attackTimer = 0;
            slapped_ = false;
            state = CardState::Idle;
            return;
        }
        // Upstream obj_xinjiang_fried_noodles/Step_0.gml: flash_speed = 3 during CARD_STATE.ATTACK!
        const int atkFlash = isSlowdown ? 6 : 3;
        const int windup = 10 * atkFlash;
        const int curCycle = std::max(windup + 1, cycle > 0 ? cycle : 90);
        if (attackTimer < curCycle - windup) {
            ++attackTimer;
            slapped_ = false;
            state = CardState::Idle;
        } else if (attackTimer < curCycle) {
            ++attackTimer;
            state = CardState::Attack;
            if (!slapped_ && attackTimer >= curCycle - 5 * atkFlash) {
                slapped_ = true;
                OnAttack(world);
            }
        } else {
            if (!slapped_) {
                OnAttack(world);
            }
            attackTimer = 0;
            slapped_ = false;
            state = CardState::Idle;
        }
    }

    void OnAttack(BattleWorld& world) override {
        const float reach = ((shape >= 2) ? 4.5f : 3.5f) * kGridCellSizeX + 20.0f;
        std::vector<EnemyBase*> targets;
        for (const auto& up : world.GetEnemies()) {
            EnemyBase* e = up.get();
            if (!e || !e->alive || e->hp <= 0.0f || e->gridRow != gridRow) continue;
            if (!CanHitNormal(world, *e)) continue;
            const float dx = e->x - x;
            if (dx > -15.0f && dx <= reach) {
                targets.push_back(e);
            }
        }
        if (targets.empty()) return;

        std::sort(targets.begin(), targets.end(),
                  [](const EnemyBase* a, const EnemyBase* b) { return a->x < b->x; });
        const float dmg = (atk > 0.0f) ? atk : 20.0f;
        if (shape == 0) {
            targets.front()->OnTakeDamage(world, dmg, DamageType::Normal);
        } else {
            for (EnemyBase* e : targets) {
                e->OnTakeDamage(world, dmg, DamageType::Normal);
            }
        }
        BattleEventBus::Instance().EmitSfx("snd_hit2", 0.60f);
    }

private:
    bool slapped_ = false;
};

// 11 & 12. king_long_bao & king_triple_long_bao (国王小笼包 & 三向国王小笼包)
class KingBunBaseCard : public CardBase {
public:
    explicit KingBunBaseCard(bool tripleMode) : tripleMode_(tripleMode) {}

    void OnCreate(BattleWorld& world) override {
        CardBase::OnCreate(world);
        maxBuns_ = (shape >= 2) ? 5 : (shape == 1 ? 3 : 2);
        bunSlots_.clear();
        bunSlots_.push_back({false, atk > 0.0f ? atk : 10.0f});
        // Occupy Overlay while hungry so Main bun cards can be dropped onto the same cell,
        // Floating support cards (ice_cream / sea_salt / soda_bubble) remain placeable,
        // and enemies can still bite the king bun!
        RelocateCardLayer(world, *this, CardLayer::Overlay);
        if (layer == CardLayer::Main) {
            RelocateCardLayer(world, *this, CardLayer::Floating);
        }
        UpdateKingSprite();
    }

    void OnStep(BattleWorld& world) override {
        if (world.IsPaused()) return;
        const bool canAct = StepCardStatusAndCheckCanAct(*this, world);
        if (!alive) return;
        if (canAct) {
            TryAbsorbCoLocatedBun(world);
            if (state == CardState::Grow) {
                ++upgradeTicks_;
                UpdateKingSprite();
                const int growDuration = 10 * (isSlowdown ? 10 : 5);
                if (upgradeTicks_ >= growDuration) {
                    upgradeTicks_ = 0;
                    state = CardState::Idle;
                    UpdateKingSprite();
                }
                return;
            }
        }
        UpdateKingSprite();
        if (!canAct) return;

        if (!HasKingTarget(world)) {
            attackTimer = 0;
            state = CardState::Idle;
            return;
        }
        const int effFlash = isSlowdown ? 10 : 5;
        const int windup = 7 * effFlash;
        const int curCycle = std::max(windup + 1, cycle > 0 ? cycle : 90);
        if (attackTimer < curCycle - windup) {
            ++attackTimer;
            state = CardState::Idle;
        } else if (attackTimer < curCycle) {
            ++attackTimer;
            state = CardState::Attack;
        } else {
            OnAttack(world);
            attackTimer = 0;
            state = CardState::Idle;
        }
    }

    void OnAttack(BattleWorld& world) override {
        if (state == CardState::Grow) return;
        if (!HasKingTarget(world)) return;

        for (size_t i = 0; i < bunSlots_.size(); ++i) {
            const BunSlot& slot = bunSlots_[i];
            const float offset = 20.0f * static_cast<float>(i);
            PendingBulletInit hCfg{};
            hCfg.vx = 8.5f;
            // Upstream obj_king_long_bao & obj_king_triple_long_bao/Other_11.gml:
            // horiz (x + 20*i, drawY - 80), vert (x, drawY - 95 +- 20*i); drawY = y + 22.
            SpawnConfiguredBullet(
                world,
                slot.isIce ? "p4b_bullet_king_ice_bun" : "p4b_bullet_king_bun",
                x + offset, y - 58.0f, gridRow,
                slot.damage, slot.isIce ? DamageType::Ice : DamageType::Normal, hCfg);

            if (tripleMode_) {
                PendingBulletInit downCfg{};
                downCfg.vy = 8.0f;
                SpawnConfiguredBullet(
                    world,
                    slot.isIce ? "p4b_bullet_king_ice_bun_vert" : "p4b_bullet_king_bun_vert",
                    x, y - 73.0f + offset, gridRow,
                    slot.damage, slot.isIce ? DamageType::Ice : DamageType::Normal, downCfg);

                PendingBulletInit upCfg{};
                upCfg.vy = -8.0f;
                SpawnConfiguredBullet(
                    world,
                    slot.isIce ? "p4b_bullet_king_ice_bun_vert" : "p4b_bullet_king_bun_vert",
                    x, y - 73.0f - offset, gridRow,
                    slot.damage, slot.isIce ? DamageType::Ice : DamageType::Normal, upCfg);
            }
        }
        BattleEventBus::Instance().EmitSfx("snd_shot", 0.65f);
    }

private:
    bool HasKingTarget(BattleWorld& world) const {
        for (const auto& up : world.GetEnemies()) {
            const EnemyBase* e = up.get();
            if (!e || !e->alive || e->hp <= 0.0f || !CanHitNormal(world, *e)) continue;
            if (e->gridRow == gridRow && e->x >= x - 20.0f) {
                return true;
            }
            if (tripleMode_ && std::fabs(e->x - x) <= 100.0f) {
                return true;
            }
        }
        return false;
    }
    struct BunSlot {
        bool isIce = false;
        float damage = 10.0f;
    };

    bool LookupAbsorbableBun(const std::string& cid, int& outAmount, bool& outIce) const {
        if (tripleMode_) {
            if (cid == "triple_long_bao" || cid == "king_triple_long_bao") {
                outAmount = 1; outIce = false; return true;
            }
            if (cid == "triple_ice_long_bao") {
                outAmount = 1; outIce = true; return true;
            }
            return false;
        }
        if (cid == "xiao_long_bao" || cid == "king_long_bao") {
            outAmount = 1; outIce = false; return true;
        }
        if (cid == "double_long_bao") {
            outAmount = 2; outIce = false; return true;
        }
        if (cid == "ice_long_bao") {
            outAmount = 1; outIce = true; return true;
        }
        if (cid == "double_ice_long_bao") {
            outAmount = 2; outIce = true; return true;
        }
        if (cid == "gatlin_long_bao") {
            outAmount = 4; outIce = false; return true;
        }
        if (cid == "gatlin_ice_long_bao") {
            outAmount = 4; outIce = true; return true;
        }
        return false;
    }

    void TryAbsorbCoLocatedBun(BattleWorld& world) {
        if (bunCount_ >= maxBuns_) return;
        for (const auto& up : world.GetCards()) {
            CardBase* other = up.get();
            if (!other || !other->alive || other->id == id) continue;
            if (other->gridCol != gridCol || other->gridRow != gridRow) continue;
            int addCount = 0;
            bool isIce = false;
            if (!LookupAbsorbableBun(other->cardId, addCount, isIce)) continue;

            if (shape >= 2) {
                ++addCount; // Upstream Step_0.gml: shape >= 2 grants +1 extra absorbed barrel!
            }
            bool absorbed = false;
            const float slotDmg = (other->atk > 0.0f) ? other->atk : (atk > 0.0f ? atk : 10.0f);
            for (int k = 0; k < addCount && bunCount_ < maxBuns_; ++k) {
                ++bunCount_;
                bunSlots_.push_back({isIce, slotDmg});
                absorbed = true;
            }
            if (absorbed) {
                if (GridCell* cell = world.GetCellMutable(gridCol, gridRow)) {
                    const int oLayer = static_cast<int>(other->layer);
                    if (cell->cardLayers[oLayer] == other->id) {
                        cell->cardLayers[oLayer] = kInvalidEntityId;
                    }
                }
                other->alive = false;
                state = CardState::Grow;
                upgradeTicks_ = 0;
                if (bunCount_ >= maxBuns_) {
                    RelocateCardLayer(world, *this, CardLayer::Main);
                }
                BattleEventBus::Instance().EmitSfx("snd_goblet_lamp_grow", 0.75f);
                UpdateKingSprite();
                break;
            }
        }
    }

    void UpdateKingSprite() {
        const int s = std::clamp(shape, 0, 2);
        const int c = std::clamp(bunCount_, 0, maxBuns_);
        const char* prefix = tripleMode_ ? "spr_king_triple_long_bao_" : "spr_king_long_bao_";
        if (state == CardState::Grow && c >= 1) {
            spriteName = std::string(prefix) + std::to_string(s) + "_upgrade_" + std::to_string(c);
        } else {
            spriteName = std::string(prefix) + std::to_string(s) + "_" + std::to_string(c);
        }
    }

    bool tripleMode_ = false;
    int bunCount_ = 0;
    int maxBuns_ = 2;
    int upgradeTicks_ = 0;
    std::vector<BunSlot> bunSlots_;
};

class KingLongBaoCard : public KingBunBaseCard {
public:
    KingLongBaoCard() : KingBunBaseCard(false) {}
};

class KingTripleLongBaoCard : public KingBunBaseCard {
public:
    KingTripleLongBaoCard() : KingBunBaseCard(true) {}
};

// 13. chili_powder (辣椒粉 / 火爆辣椒粉 / 魔鬼辣椒粉)
class ChiliPowderCard : public CardBase {
public:
    void OnCreate(BattleWorld& world) override {
        CardBase::OnCreate(world);
        spriteName = ShapeSuffixSprite("spr_chili_powder", shape, 2);
        invincible = true;
        originCycle = 0;
        cycle = 0;
        // Upstream cards_init.gml per-star flame_produce table [0..16] for chili_powder:
        static constexpr std::array<int, 17> kStarFlameProduce{{
            25, 26, 27, 28, 29, 30, 31, 32, 33, 35, 37, 39, 41, 44, 48, 52, 56
        }};
        const int clampedStar = std::clamp(star, 0, 16);
        flameProduce = std::max(flameProduce, kStarFlameProduce[static_cast<size_t>(clampedStar)]);
    }

    void OnStep(BattleWorld& world) override {
        if (world.IsPaused()) return;
        CardBase::OnStep(world);
        if (!alive) return;

        if (!triggered_) {
            for (const auto& up : world.GetEnemies()) {
                const EnemyBase* e = up.get();
                if (!e || !e->alive || e->hp <= 0.0f || e->gridRow != gridRow) continue;
                if (e->feature == TargetFeature::Underground || e->state == EnemyState::Dig ||
                    IsStealthedGhost(world, *e)) {
                    continue;
                }
                if (std::fabs(e->x - x) <= 121.0f) {
                    triggered_ = true;
                    windup_ = isSlowdown ? 80 : 40;
                    state = CardState::Attack;
                    break;
                }
            }
            return;
        }

        if (isFrozen || isMedusaStatue || state == CardState::Sleep) {
            return;
        }

        --windup_;
        if (windup_ <= 0) {
            Detonate(world);
            alive = false;
        }
    }

    void OnDestroy(BattleWorld& world) override {
        // Upstream obj_chili_powder/Destroy_0.gml: blast always triggers on destroy/shovel,
        // while flames only drop when enemy_encounted (triggered_) is true!
        if (!exploded_) {
            Detonate(world);
        }
    }

private:
    void Detonate(BattleWorld& world) {
        if (exploded_) return;
        exploded_ = true;
        const float dmg = (atk > 0.0f) ? atk : 900.0f;
        const BombRect rects[2] = {
            BombRect{2.0f * kGridCellSizeX, 0},
            BombRect{100.0f, 1}};
        const BombRect s2Rects[1] = {BombRect{200.0f, 1}};
        const BombRect* activeRects = (shape < 2) ? rects : s2Rects;
        const size_t rectCount = (shape < 2) ? 2u : 1u;
        for (const auto& up : world.GetEnemies()) {
            EnemyBase* e = up.get();
            if (!e || !e->alive || e->hp <= 0.0f) continue;
            if (BombInBlast(*e, x, gridRow, activeRects, rectCount)) {
                BombHitEnemy(world, *e, dmg);
            }
        }
        if (triggered_) {
            // Upstream v3.2.0: shape 0 drops 2 flames; shape >= 1 (1转/2转) drops 4 flames!
            const int flameCount = (shape >= 1) ? 4 : 2;
            const int flameValue = (flameProduce > 0) ? flameProduce : 25;
            for (int i = 0; i < flameCount; ++i) {
                const float fx = x + static_cast<float>((i - 1) * 22);
                world.SpawnFlame(fx, y - 50.0f, y + 12.0f, flameValue);
            }
        }
        BattleEventBus::Instance().EmitVfx("spr_chili_powder_explode", x, y, 1.9f, 28);
        if (shape < 2) {
            BattleEventBus::Instance().EmitVfx("spr_wine_bottle_bomb_explode", x, y, 1.7f, 35);
        }
        BattleEventBus::Instance().EmitSfx("snd_coke_bomb_explode", 0.90f);
    }

    bool triggered_ = false;
    bool exploded_ = false;
    int windup_ = 40;
};

// 14. tang_hu_lu (糖葫芦炮弹 / 水果糖葫芦弹 / 七彩糖葫芦弹)
class TangHuLuCard : public CardBase {
public:
    void OnCreate(BattleWorld& world) override {
        CardBase::OnCreate(world);
        spriteName = ShapeSuffixSprite("spr_tang_hu_lu", shape, 2);
    }

    void OnStep(BattleWorld& world) override {
        if (world.IsPaused()) return;
        if (!StepCardStatusAndCheckCanAct(*this, world)) return;

        EnemyBase* air = FindPriorityAirEnemy(world);
        if (!air) {
            attackTimer = 0;
            shotMask_ = 0;
            state = CardState::Idle;
            return;
        }
        const int effFlash = isSlowdown ? 10 : 5;
        const int windup = 15 * effFlash;
        const int curCycle = std::max(windup + 1, cycle > 0 ? cycle : 150);
        if (attackTimer < curCycle - windup) {
            ++attackTimer;
            shotMask_ = 0;
            state = CardState::Idle;
        } else if (attackTimer < curCycle) {
            ++attackTimer;
            state = CardState::Attack;
            if ((shotMask_ & 1) == 0 && attackTimer >= curCycle - 30) {
                shotMask_ |= 1;
                FireAt(world, *air);
            }
            if (shape >= 2 && (shotMask_ & 2) == 0 && attackTimer >= curCycle - 15) {
                shotMask_ |= 2;
                FireAt(world, *air);
            }
        } else {
            if ((shotMask_ & 1) == 0) {
                FireAt(world, *air);
            }
            if (shape >= 2 && (shotMask_ & 2) == 0) {
                FireAt(world, *air);
            }
            attackTimer = 0;
            shotMask_ = 0;
            state = CardState::Idle;
        }
    }

    void OnAttack(BattleWorld& world) override {
        EnemyBase* air = FindPriorityAirEnemy(world);
        if (!air) return;
        FireAt(world, *air);
        if (shape >= 2) {
            FireAt(world, *air);
        }
    }

private:
    static EnemyBase* FindPriorityAirEnemy(BattleWorld& world) {
        EnemyBase* best = nullptr;
        for (const auto& up : world.GetEnemies()) {
            EnemyBase* e = up.get();
            if (!e || !e->alive || e->hp <= 0.0f) continue;
            if (e->feature != TargetFeature::Air || IsStealthedGhost(world, *e)) continue;
            if (!best || e->x < best->x ||
                (std::fabs(e->x - best->x) < 1.0f && e->maxHp > best->maxHp)) {
                best = e;
            }
        }
        return best;
    }

    void FireAt(BattleWorld& world, const EnemyBase& target) {
        PendingBulletInit cfg{};
        cfg.shape = shape;
        cfg.targetEnemyId = target.id;
        // Upstream obj_tang_hu_lu/Other_11.gml: (x, drawY - 95); drawY = y + 22 -> y - 73.
        SpawnConfiguredBullet(world, "p4b_bullet_tanghulu",
                              x, y - 73.0f, gridRow, atk > 0.0f ? atk : 100.0f,
                              DamageType::Pierce, cfg);
        BattleEventBus::Instance().EmitSfx("snd_shot", 0.65f);
    }

    int shotMask_ = 0;
};

// 15. beef_hotpot (肥牛火锅 / 酸汤肥牛锅 / 海鲜肥牛锅)
class BeefHotpotCard : public CardBase {
public:
    void OnCreate(BattleWorld& world) override {
        CardBase::OnCreate(world);
        spriteName = ShapeSuffixSprite("spr_beef_hotpot", shape, 2);
    }

    void OnStep(BattleWorld& world) override {
        if (world.IsPaused()) return;
        if (!StepCardStatusAndCheckCanAct(*this, world)) return;

        const float reach = ((shape >= 1) ? 5.5f : 4.5f) * kGridCellSizeX;
        if (FindNearestRowTarget(world, gridRow, x - 20.0f, reach, false) == nullptr) {
            attackTimer = 0;
            steamed_ = false;
            state = CardState::Idle;
            return;
        }
        const int effFlash = isSlowdown ? 10 : 5;
        const int windup = 43 * effFlash;
        const int curCycle = std::max(windup + 1, cycle > 0 ? cycle : 240);
        if (attackTimer < curCycle - windup) {
            ++attackTimer;
            steamed_ = false;
            state = CardState::Idle;
        } else if (attackTimer < curCycle) {
            ++attackTimer;
            state = CardState::Attack;
            if (!steamed_ && attackTimer >= curCycle - 34 * effFlash) {
                steamed_ = true;
                OnAttack(world);
            }
        } else {
            if (!steamed_) {
                OnAttack(world);
            }
            attackTimer = 0;
            steamed_ = false;
            state = CardState::Idle;
        }
    }

    void OnAttack(BattleWorld& world) override {
        const float reach = ((shape >= 1) ? 5.5f : 4.5f) * kGridCellSizeX;
        if (!FindNearestRowTarget(world, gridRow, x - 20.0f, reach, false)) {
            return;
        }
        PendingBulletInit cfg{};
        cfg.shape = shape;
        // Upstream obj_beef_hotpot/Other_11.gml: (x, drawY - 75); drawY = y + 22 -> y - 53.
        SpawnConfiguredBullet(world, "p4b_bullet_beef_hotpot",
                              x, y - 53.0f, gridRow, atk > 0.0f ? atk : 12.0f,
                              DamageType::Pierce, cfg);
        BattleEventBus::Instance().EmitSfx("snd_coffee_pot_attack", 0.65f);
    }

private:
    bool steamed_ = false;
};

// 16. spicy_pot (麻辣香锅 / 孜然羊肉锅 / 酱香鱿鱼锅)
class SpicyPotCard : public CardBase {
public:
    void OnCreate(BattleWorld& world) override {
        CardBase::OnCreate(world);
        spriteName = ShapeSuffixSprite("spr_spicy_pot", shape, 2);
    }

    void OnStep(BattleWorld& world) override {
        if (world.IsPaused()) return;
        if (!StepCardStatusAndCheckCanAct(*this, world)) return;

        if (!HasThreeRowTarget(world)) {
            attackTimer = 0;
            swept_ = false;
            state = CardState::Idle;
            return;
        }
        const int effFlash = isSlowdown ? 10 : 5;
        const int windup = 25 * effFlash;
        const int curCycle = std::max(windup + 1, cycle > 0 ? cycle : 180);
        if (attackTimer < curCycle - windup) {
            ++attackTimer;
            swept_ = false;
            state = CardState::Idle;
        } else if (attackTimer < curCycle) {
            ++attackTimer;
            state = CardState::Attack;
            if (!swept_ && attackTimer >= curCycle - 6 * effFlash) {
                swept_ = true;
                OnAttack(world);
            }
        } else {
            if (!swept_) {
                OnAttack(world);
            }
            attackTimer = 0;
            swept_ = false;
            state = CardState::Idle;
        }
    }

    void OnAttack(BattleWorld& world) override {
        if (!HasThreeRowTarget(world)) return;

        PendingBulletInit cfg{};
        cfg.shape = shape;
        cfg.startCol = gridCol;
        // Upstream obj_spicy_pot/Other_11.gml: (x, drawY - 45); drawY = y + 22 -> y - 23.
        SpawnConfiguredBullet(world, "p4b_bullet_spicy_pot",
                              x, y - 23.0f, gridRow, atk > 0.0f ? atk : 40.0f,
                              DamageType::Pierce, cfg);
        BattleEventBus::Instance().EmitSfx("snd_coffee_pot_attack", 0.70f);
    }

private:
    bool HasThreeRowTarget(BattleWorld& world) const {
        const float reach = ((shape >= 1) ? 5.5f : 4.5f) * kGridCellSizeX;
        for (const auto& up : world.GetEnemies()) {
            const EnemyBase* e = up.get();
            if (!e || !e->alive || e->hp <= 0.0f || !CanHitNormal(world, *e)) continue;
            const float dx = e->x - x;
            if (std::abs(e->gridRow - gridRow) <= 1 && dx > -20.0f && dx <= reach) {
                return true;
            }
        }
        return false;
    }

    bool swept_ = false;
};

// 17. pan_fried_bun (生煎锅 / 水煎包锅 / 驴肉火烧锅)
class PanFriedBunCard : public CardBase {
public:
    void OnCreate(BattleWorld& world) override {
        CardBase::OnCreate(world);
        spriteName = ShapeSuffixSprite("spr_pan_fried_bun", shape, 2);
    }

    void OnStep(BattleWorld& world) override {
        if (world.IsPaused()) return;
        if (!StepCardStatusAndCheckCanAct(*this, world)) return;

        if (FindBestThreeRowTarget(world) == nullptr) {
            attackTimer = 0;
            lobbed_ = false;
            state = CardState::Idle;
            return;
        }
        const int effFlash = isSlowdown ? 10 : 5;
        const int windup = 15 * effFlash;
        const int curCycle = std::max(windup + 1, cycle > 0 ? cycle : 180);
        if (attackTimer < curCycle - windup) {
            ++attackTimer;
            lobbed_ = false;
            state = CardState::Idle;
        } else if (attackTimer < curCycle) {
            ++attackTimer;
            state = CardState::Attack;
            if (!lobbed_ && attackTimer >= curCycle - 30) {
                lobbed_ = true;
                OnAttack(world);
            }
        } else {
            if (!lobbed_) {
                OnAttack(world);
            }
            attackTimer = 0;
            lobbed_ = false;
            state = CardState::Idle;
        }
    }

    void OnAttack(BattleWorld& world) override {
        EnemyBase* best = FindBestThreeRowTarget(world);
        if (!best) return;

        const float dist = std::max(60.0f, best->x - (x + 40.0f));
        const float flight = std::clamp(30.0f + (dist / 1000.0f) * 45.0f, 30.0f, 75.0f);
        const float predictedX = std::max(x, best->x - best->moveSpeed * flight - 40.0f);

        PendingBulletInit cfg{};
        cfg.shape = shape;
        cfg.targetX = predictedX;
        cfg.targetRow = best->gridRow;
        cfg.throwerY = y;
        cfg.targetEnemyId = best->id;
        // Upstream obj_pan_fried_bun/Other_11.gml: (x + 40, drawY - 95); drawY = y + 22 -> y - 73.
        SpawnConfiguredBullet(world, "p4b_bullet_pan_bun",
                              x + 40.0f, y - 73.0f, best->gridRow,
                              atk > 0.0f ? atk : 4.0f, DamageType::Lobbed, cfg);
        BattleEventBus::Instance().EmitSfx("snd_throw", 0.65f);
    }

private:
    EnemyBase* FindBestThreeRowTarget(BattleWorld& world) const {
        EnemyBase* best = nullptr;
        int minColDist = 9999;
        for (const auto& up : world.GetEnemies()) {
            EnemyBase* e = up.get();
            if (!e || !e->alive || e->hp <= 0.0f) continue;
            if (!CanHitThrow(world, *e)) continue;
            if (std::abs(e->gridRow - gridRow) <= 1 &&
                e->gridCol >= gridCol && e->gridCol <= world.GetCols()) {
                const int d = e->gridCol - gridCol;
                if (d < minColDist || (d == minColDist && best && e->x < best->x)) {
                    minColDist = d;
                    best = e;
                }
            }
        }
        return best;
    }

    bool lobbed_ = false;
};

// 18. coal_starfish (炭烧海星 / 芝士焗海星 / 芥末海星刺身)
class CoalStarfishCard : public CardBase {
public:
    void OnCreate(BattleWorld& world) override {
        CardBase::OnCreate(world);
        spriteName = ShapeSuffixSprite("spr_coal_starfish", shape, 2);
    }

    void OnStep(BattleWorld& world) override {
        if (world.IsPaused()) return;
        if (shape < 1) {
            ++drownTimer_;
            if (drownTimer_ % 60 == 0 && !HasSodaBubbleOrWater(world, gridCol, gridRow)) {
                OnDamaged(world, 0.05f * maxHp);
                if (!alive) return;
            }
        }
        if (!StepCardStatusAndCheckCanAct(*this, world)) return;

        if (!HasStarTarget(world)) {
            attackTimer = 0;
            shotMask_ = 0;
            state = CardState::Idle;
            return;
        }
        const int effFlash = isSlowdown ? 10 : 5;
        const int atkFrames = (shape >= 2) ? 16 : 21;
        const int windup = atkFrames * effFlash;
        const int curCycle = std::max(windup + 1, cycle > 0 ? cycle : 120);
        if (attackTimer < curCycle - windup) {
            ++attackTimer;
            shotMask_ = 0;
            state = CardState::Idle;
        } else if (attackTimer < curCycle) {
            ++attackTimer;
            state = CardState::Attack;
            if ((shotMask_ & 1) == 0 && attackTimer >= curCycle - 8 * effFlash) {
                shotMask_ |= 1;
                FireFiveStarVolley(world);
            }
            if (shape >= 2 && (shotMask_ & 2) == 0 && attackTimer >= curCycle - 5 * effFlash) {
                shotMask_ |= 2;
                FireFiveStarVolley(world);
            }
        } else {
            if ((shotMask_ & 1) == 0) {
                FireFiveStarVolley(world);
            }
            if (shape >= 2 && (shotMask_ & 2) == 0) {
                FireFiveStarVolley(world);
            }
            attackTimer = 0;
            shotMask_ = 0;
            state = CardState::Idle;
        }
    }

    void OnAttack(BattleWorld& world) override {
        if (!HasStarTarget(world)) return;

        FireFiveStarVolley(world);
        if (shape >= 2) {
            FireFiveStarVolley(world);
        }
    }

private:
    bool HasStarTarget(BattleWorld& world) const {
        for (const auto& up : world.GetEnemies()) {
            const EnemyBase* e = up.get();
            if (!e || !e->alive || e->hp <= 0.0f || !CanHitNormal(world, *e)) continue;
            if (e->gridRow == gridRow || e->gridCol >= gridCol) {
                return true;
            }
        }
        return false;
    }

    void FireFiveStarVolley(BattleWorld& world) {
        struct Dir { float ox; float oy; float vx; float vy; bool sameRowOnly; };
        // Upstream obj_coal_starfish/Other_11.gml: (-40,-45), (0,-45), (0,-95), (+40,-45), (+40,-45) + footOffset 22.
        static constexpr std::array<Dir, 5> kDirs{{
            {-40.0f, -23.0f, -8.0f,  0.0f, true},
            {  0.0f, -23.0f,  0.0f,  8.0f, false},
            {  0.0f, -73.0f,  0.0f, -8.0f, false},
            { 40.0f, -23.0f,  6.0f, -4.5f, false},
            { 40.0f, -23.0f,  6.0f,  4.5f, false},
        }};
        const float dmg = (atk > 0.0f) ? atk : 13.0f;
        for (const auto& d : kDirs) {
            PendingBulletInit cfg{};
            cfg.shape = shape;
            cfg.vx = d.vx;
            cfg.vy = d.vy;
            cfg.rowRestricted = d.sameRowOnly;
            SpawnConfiguredBullet(world, "p4b_bullet_starfish",
                                  x + d.ox, y + d.oy, gridRow, dmg, DamageType::Normal, cfg);
        }
        BattleEventBus::Instance().EmitSfx("snd_shot", 0.65f);
    }

    int drownTimer_ = 0;
    int shotMask_ = 0;
};

// 19. curry_lobster_cannon (咖喱龙虾炮 / 麻辣龙虾炮 / 加农龙虾炮)
class CurryLobsterCannonCard : public CardBase {
public:
    void OnCreate(BattleWorld& world) override {
        CardBase::OnCreate(world);
        spriteName = ShapeSuffixSprite("spr_curry_lobster_cannon", shape, 2);
    }

    void OnStep(BattleWorld& world) override {
        if (world.IsPaused()) return;
        if (shape < 1) {
            ++drownTimer_;
            if (drownTimer_ % 60 == 0 && !HasSodaBubbleOrWater(world, gridCol, gridRow)) {
                OnDamaged(world, 0.05f * maxHp);
                if (!alive) return;
            }
        }
        if (!StepCardStatusAndCheckCanAct(*this, world)) return;

        if (!HasCurryTarget(world)) {
            attackTimer = 0;
            shotMask_ = 0;
            state = CardState::Idle;
            return;
        }
        const int effFlash = isSlowdown ? 10 : 5;
        const int windup = 21 * effFlash;
        const int curCycle = std::max(windup + 1, cycle > 0 ? cycle : 240);
        if (attackTimer < curCycle - windup) {
            ++attackTimer;
            shotMask_ = 0;
            state = CardState::Idle;
        } else if (attackTimer < curCycle) {
            ++attackTimer;
            state = CardState::Attack;
            if ((shotMask_ & 1) == 0 && attackTimer >= curCycle - 30) {
                shotMask_ |= 1;
                LaunchShell(world);
            }
            if ((shotMask_ & 2) == 0 && attackTimer >= curCycle - 15) {
                shotMask_ |= 2;
                LaunchShell(world);
            }
        } else {
            if ((shotMask_ & 1) == 0) {
                LaunchShell(world);
            }
            if ((shotMask_ & 2) == 0) {
                LaunchShell(world);
            }
            if (shape >= 2) {
                LaunchShell(world);
            }
            attackTimer = 0;
            shotMask_ = 0;
            state = CardState::Idle;
        }
    }

    void OnAttack(BattleWorld& world) override {
        const int totalShells = (shape >= 2) ? 3 : 2;
        for (int i = 0; i < totalShells; ++i) {
            if (!LaunchShell(world)) return;
        }
    }

private:
    bool HasCurryTarget(BattleWorld& world) const {
        for (const auto& up : world.GetEnemies()) {
            const EnemyBase* e = up.get();
            if (e && e->alive && e->hp > 0.0f && !IsCurryUnhittable(world, *e)) {
                return true;
            }
        }
        return false;
    }

    bool LaunchShell(BattleWorld& world) {
        const EnemyBase* best = nullptr;
        for (const auto& up : world.GetEnemies()) {
            const EnemyBase* e = up.get();
            if (!e || !e->alive || e->hp <= 0.0f) continue;
            if (IsCurryUnhittable(world, *e)) continue;
            if (!best || e->maxHp > best->maxHp ||
                (e->maxHp == best->maxHp && e->x < best->x)) {
                best = e;
            }
        }
        if (!best) return false;

        PendingBulletInit cfg{};
        cfg.shape = shape;
        cfg.targetCol = std::clamp(best->gridCol, 0, std::max(0, world.GetCols() - 1));
        cfg.targetRow = std::clamp(best->gridRow, 0, std::max(0, world.GetRows() - 1));
        // Upstream obj_curry_lobster_cannon/Other_11.gml: (x, drawY - 90); drawY = y + 22 -> y - 68.
        SpawnConfiguredBullet(world, "p4b_bullet_curry_shell",
                              x, y - 68.0f, gridRow, atk > 0.0f ? atk : 60.0f,
                              DamageType::Lobbed, cfg);
        BattleEventBus::Instance().EmitSfx("snd_throw", 0.70f);
        return true;
    }

    int drownTimer_ = 0;
    int shotMask_ = 0;
};

// 20. soda_bubble (苏打气泡 / 五彩香皂泡泡)
class SodaBubbleCard : public CardBase {
public:
    void OnCreate(BattleWorld& world) override {
        CardBase::OnCreate(world);
        for (const auto& up : world.GetCards()) {
            CardBase* other = up.get();
            if (other && other->alive && other->id != id && other->cardId == "soda_bubble" &&
                other->gridCol == gridCol && other->gridRow == gridRow) {
                other->alive = false;
            }
        }
        // Occupy Floating (or Overlay) so Main undersea/land cards can sit inside the bubble!
        RelocateCardLayer(world, *this, CardLayer::Floating);
        if (layer == CardLayer::Main) {
            RelocateCardLayer(world, *this, CardLayer::Overlay);
        }
        spriteName = TieredDamageSprite("spr_soda_bubble", shape, 1, hp, maxHp);
    }

    void OnDamaged(BattleWorld& world, float damage) override {
        CardBase::OnDamaged(world, damage);
        spriteName = TieredDamageSprite("spr_soda_bubble", shape, 1, hp, maxHp);
    }

    void OnStep(BattleWorld& world) override {
        if (world.IsPaused()) return;
        CardBase::OnStep(world);
        if (!alive) return;
        spriteName = TieredDamageSprite("spr_soda_bubble", shape, 1, hp, maxHp);
    }
};

// 21. horseshoe_crab_bread (老虎蟹面包 / 帝王蟹面包 - stops swordfish dash!)
class HorseshoeCrabBreadCard : public CardBase {
public:
    void OnCreate(BattleWorld& world) override {
        CardBase::OnCreate(world);
        spriteName = TieredDamageSprite("spr_horseshoe_crab_bread", shape, 1, hp, maxHp);
    }

    void OnDamaged(BattleWorld& world, float damage) override {
        CardBase::OnDamaged(world, damage);
        spriteName = TieredDamageSprite("spr_horseshoe_crab_bread", shape, 1, hp, maxHp);
    }

    void OnStep(BattleWorld& world) override {
        if (world.IsPaused()) return;
        if (shape < 1) {
            ++drownTimer_;
            if (drownTimer_ % 60 == 0 && !HasSodaBubbleOrWater(world, gridCol, gridRow)) {
                OnDamaged(world, 0.05f * maxHp);
            }
        }
        // Intercept dashing swordfish_mouse / high-speed chargers on contact
        for (const auto& up : world.GetEnemies()) {
            EnemyBase* e = up.get();
            if (!e || !e->alive || e->hp <= 0.0f || e->gridRow != gridRow) continue;
            if (std::fabs(e->x - x) <= 76.0f) {
                const bool isSwordfishOrDasher =
                    (e->enemyId == "swordfish_mouse" || e->enemyId == "charge_spring_mouse" ||
                     e->enemyId == "sandboarding_mouse" ||
                     (e->moveSpeed * e->moveSpeedModify >= 2.0f));
                if (isSwordfishOrDasher && stoppedDashers_.count(e->id) == 0) {
                    stoppedDashers_.insert(e->id);
                    e->moveSpeed = std::min(e->moveSpeed, 0.45f);
                    e->moveSpeedModify = std::min(e->moveSpeedModify, 1.0f);
                    if (!IsFreezeStunImmuneEnemy(*e)) {
                        e->stunTimer = std::max(e->stunTimer, 60);
                        e->isStun = true;
                    }
                    BattleEventBus::Instance().EmitSfx("snd_hit3", 0.75f);
                }
            }
        }
        spriteName = TieredDamageSprite("spr_horseshoe_crab_bread", shape, 1, hp, maxHp);
        CardBase::OnStep(world);
    }

private:
    int drownTimer_ = 0;
    std::unordered_set<EntityId> stoppedDashers_;
};

// 22. sugar_ball_pult (全能糖球投手 / 水果糖全能投手 / 可可糖全能投手)
class SugarBallPultCard : public CardBase {
public:
    void OnCreate(BattleWorld& world) override {
        CardBase::OnCreate(world);
        spriteName = ShapeSuffixSprite("spr_sugar_ball_pult", shape, 2);
    }

    void OnStep(BattleWorld& world) override {
        if (world.IsPaused()) return;
        if (!StepCardStatusAndCheckCanAct(*this, world)) return;

        if (FindBestTarget(world) == nullptr) {
            attackTimer = 0;
            shotMask_ = 0;
            state = CardState::Idle;
            return;
        }
        const int effFlash = isSlowdown ? 10 : 5;
        const int windup = 9 * effFlash;
        const int curCycle = std::max(windup + 1, cycle > 0 ? cycle : 150);
        if (attackTimer < curCycle - windup) {
            ++attackTimer;
            shotMask_ = 0;
            state = CardState::Idle;
        } else if (attackTimer < curCycle) {
            ++attackTimer;
            state = CardState::Attack;
            if ((shotMask_ & 1) == 0 && attackTimer >= curCycle - 30) {
                shotMask_ |= 1;
                LobTrackingSugarBall(world);
            }
            if (shape >= 2 && (shotMask_ & 2) == 0 && attackTimer >= curCycle - 20) {
                shotMask_ |= 2;
                LobTrackingSugarBall(world);
            }
        } else {
            if ((shotMask_ & 1) == 0) {
                LobTrackingSugarBall(world);
            }
            if (shape >= 2 && (shotMask_ & 2) == 0) {
                LobTrackingSugarBall(world);
            }
            attackTimer = 0;
            shotMask_ = 0;
            state = CardState::Idle;
        }
    }

    void OnAttack(BattleWorld& world) override {
        if (!LobTrackingSugarBall(world)) return;
        if (shape >= 2) {
            LobTrackingSugarBall(world);
        }
    }

private:
    EnemyBase* FindBestTarget(BattleWorld& world) const {
        EnemyBase* best = nullptr;
        int minColDist = 9999;
        for (const auto& up : world.GetEnemies()) {
            EnemyBase* e = up.get();
            if (!e || !e->alive || e->hp <= 0.0f) continue;
            if (!CanHitThrow(world, *e)) continue;
            if (std::abs(e->gridRow - gridRow) <= 1 && e->gridCol >= gridCol) {
                const int d = e->gridCol - gridCol;
                if (d < minColDist || (d == minColDist && best && e->x < best->x)) {
                    minColDist = d;
                    best = e;
                }
            }
        }
        return best;
    }

    bool LobTrackingSugarBall(BattleWorld& world) {
        EnemyBase* best = FindBestTarget(world);
        if (!best) return false;

        const float dist = std::max(80.0f, best->x - x);
        const float flight = std::clamp(30.0f + (dist / 1000.0f) * 45.0f, 30.0f, 75.0f);
        const float predictedX = std::max(x, best->x - best->moveSpeed * flight - 45.0f);

        PendingBulletInit cfg{};
        cfg.shape = shape;
        cfg.targetRow = best->gridRow;
        cfg.targetX = predictedX;
        cfg.targetEnemyId = best->id;
        // Upstream obj_sugar_ball_pult/Other_11.gml: (x - 40, drawY - 125); drawY = y + 22 -> y - 103.
        SpawnConfiguredBullet(world, "p4b_bullet_sugar_ball",
                              x - 40.0f, y - 103.0f, best->gridRow,
                              atk > 0.0f ? atk : 55.0f, DamageType::Lobbed, cfg);
        BattleEventBus::Instance().EmitSfx("snd_throw", 0.65f);
        return true;
    }

    int shotMask_ = 0;
};

// 23. pizza_oven (迷你披萨炉 / 香脆披萨炉 / 拉丝披萨炉)
class PizzaOvenCard : public CardBase {
public:
    void OnCreate(BattleWorld& world) override {
        CardBase::OnCreate(world);
        spriteName = ShapeSuffixSprite("spr_pizza_oven", shape, 2);
    }

    void OnStep(BattleWorld& world) override {
        if (world.IsPaused()) return;
        if (!StepCardStatusAndCheckCanAct(*this, world)) return;

        const int effFlash = isSlowdown ? 10 : 5;
        const int windup = 10 * effFlash;
        const int curCycle = std::max(windup + 1, cycle > 0 ? cycle : 180);
        if (attackTimer < curCycle - windup) {
            ++attackTimer;
            shotMask_ = 0;
            state = CardState::Idle;
        } else if (attackTimer < curCycle) {
            ++attackTimer;
            state = CardState::Attack;
            if ((shotMask_ & 1) == 0 && attackTimer >= curCycle - 20) {
                shotMask_ |= 1;
                LaunchPizza(world);
            }
            if (shape >= 2 && (shotMask_ & 2) == 0 && attackTimer >= curCycle - 5) {
                shotMask_ |= 2;
                LaunchPizza(world);
            }
        } else {
            if ((shotMask_ & 1) == 0) {
                LaunchPizza(world);
            }
            if (shape >= 2 && (shotMask_ & 2) == 0) {
                LaunchPizza(world);
            }
            attackTimer = 0;
            shotMask_ = 0;
            state = CardState::Idle;
        }
    }

    void OnAttack(BattleWorld& world) override {
        // Upstream obj_pizza_oven/Step_0.gml & Other_11.gml: fires unconditionally every cycle
        // toward column 9 (col 8 + 60px), dealing 15x atk contact damage while >200px before target_x.
        LaunchPizza(world);
        if (shape >= 2) {
            LaunchPizza(world);
        }
    }

private:
    void LaunchPizza(BattleWorld& world) {
        const int col9 = std::min(8, std::max(0, world.GetCols() - 1));
        PendingBulletInit cfg{};
        cfg.shape = shape;
        cfg.targetX = world.GridToWorld(col9, gridRow).x + 60.0f;
        cfg.targetEnemyId = kInvalidEntityId;
        // Upstream obj_pizza_oven/Other_11.gml: (x + 40, drawY - 70); drawY = y + 22 -> y - 48.
        SpawnConfiguredBullet(world, "p4b_bullet_pizza",
                              x + 40.0f, y - 48.0f, gridRow,
                              atk > 0.0f ? atk : 5.0f, DamageType::Pierce, cfg);
    }

    int shotMask_ = 0;
};

// 24. fruit_tart (美味水果塔 / 风车水果塔 / 巧克力水果塔)
class FruitTartCard : public CardBase {
public:
    void OnCreate(BattleWorld& world) override {
        CardBase::OnCreate(world);
        spriteName = ShapeSuffixSprite("spr_fruit_tart", shape, 2);
        originCycle = 0;
        cycle = 0;
    }

    void OnStep(BattleWorld& world) override {
        if (world.IsPaused()) return;
        CardBase::OnStep(world);
        if (!alive || hp <= 0.0f) return;

        // Buff only bullets that explicitly opted into usesAtkBonus = true in OnCreate.
        for (const auto& up : world.GetBullets()) {
            BulletBase* b = up.get();
            if (!b || !b->alive || b->atkModified || !b->usesAtkBonus) continue;
            ApplyFruitTartBonusIfEligible(world, *b);
        }
    }
};

// 25. rabbit_lantern (玉兔灯笼 / 广寒玉兔灯笼 / 莲花玉兔灯笼)
class RabbitLanternCard : public CardBase {
public:
    void OnCreate(BattleWorld& world) override {
        CardBase::OnCreate(world);
        spriteName = ShapeSuffixSprite("spr_rabbit_lantern", shape, 2);
        originCycle = 0;
        cycle = 0;
        explodeTimer_ = (shape >= 2) ? 120 : 240;
    }

    void OnStep(BattleWorld& world) override {
        if (world.IsPaused()) return;
        CardBase::OnStep(world);
        if (!alive) return;

        if (!isFrozen && !isMedusaStatue) {
            --explodeTimer_;
        }
        if (explodeTimer_ <= 0) {
            invincible = true;
            state = CardState::Attack;
            ++detonateAnim_;
            const int finishTicks = isSlowdown ? 18 : 9;
            if (detonateAnim_ >= finishTicks) {
                Detonate(world);
            }
        }
    }

private:
    void Detonate(BattleWorld& world) {
        const float dmg = (atk > 0.0f) ? atk : 1800.0f;
        for (const auto& up : world.GetEnemies()) {
            EnemyBase* e = up.get();
            if (!e || !e->alive || e->hp <= 0.0f) continue;
            if (BombInBlast(*e, x, gridRow, 200.0f, 1)) {
                BombHitEnemy(world, *e, dmg);
            }
        }
        PendingBulletInit cfg{};
        cfg.shape = shape;
        SpawnConfiguredBullet(world, "p4b_bullet_lantern_burn",
                              x, y, gridRow, 25.0f, DamageType::Fire, cfg);
        for (int dr = -1; dr <= 1; ++dr) {
            for (int dc = -1; dc <= 1; ++dc) {
                const int c = gridCol + dc;
                const int r = gridRow + dr;
                if (world.IsInsideGrid(c, r)) {
                    const WorldPos p = world.GridToWorld(c, r);
                    BattleEventBus::Instance().EmitVfx("spr_rabbit_lantern_effect", p.x, p.y, 1.6f, 30);
                }
            }
        }
        BattleEventBus::Instance().EmitVfx(
            ShapeSuffixSprite("spr_rabbit_lantern_explode", shape, 2), x, y, 2.0f, 28);
        BattleEventBus::Instance().EmitSfx("snd_coke_bomb_explode", 0.95f);
        alive = false;
    }

    int explodeTimer_ = 240;
    int detonateAnim_ = 0;
};

// 26. delicacy_firework (美食烟花 / 美食爆竹 / 美食礼花)
class DelicacyFireworkCard : public CardBase {
public:
    void OnCreate(BattleWorld& world) override {
        CardBase::OnCreate(world);
        spriteName = ShapeSuffixSprite("spr_delicacy_firework", shape, 2);
        invincible = true;
        originCycle = 0;
        cycle = 0;
        fuse_ = 50;
    }

    void OnStep(BattleWorld& world) override {
        if (world.IsPaused()) return;
        CardBase::OnStep(world);
        if (!alive) return;

        --fuse_;
        if (fuse_ <= 0) {
            const BombRect rects[1] = {
                shape >= 2 ? BombRect{320.0f, 2} : BombRect{200.0f, 1}};
            const int flameVal = (shape >= 1) ? 25 : 15;
            const float dmg = (atk > 0.0f) ? atk : 900.0f;
            for (const auto& up : world.GetEnemies()) {
                EnemyBase* e = up.get();
                if (!e || !e->alive || e->hp <= 0.0f) continue;
                if (BombInBlast(*e, x, gridRow, rects, 1)) {
                    BombHitEnemy(world, *e, dmg, false, "spr_mouse_ash_death", flameVal);
                }
            }
            BattleEventBus::Instance().EmitVfx(
                ShapeSuffixSprite("spr_delicacy_firework_explode", shape, 2),
                x, y, (shape >= 2) ? 2.2f : 1.9f, (shape >= 2) ? 116 : 92);
            BattleEventBus::Instance().EmitSfx("snd_coke_bomb_explode", 0.95f);
            alive = false;
        }
    }

private:
    int fuse_ = 50;
};

// 27. sugar_roxburghii (糖渍刺梨 / 烟熏刺梨 / 生腌酸刺梨)
class SugarRoxburghiiCard : public CardBase {
public:
    void OnCreate(BattleWorld& world) override {
        CardBase::OnCreate(world);
        spriteName = ShapeSuffixSprite("spr_sugar_roxburghii", shape, 2);
    }

    void OnStep(BattleWorld& world) override {
        if (world.IsPaused()) return;
        if (!StepCardStatusAndCheckCanAct(*this, world)) return;
        // Upstream Step_0.gml: instant puncture against heavy vehicles & tires!
        bool hasEnemy = false;
        for (const auto& up : world.GetEnemies()) {
            EnemyBase* e = up.get();
            if (!e || !e->alive || e->hp <= 0.0f || e->gridRow != gridRow) continue;
            if (e->feature == TargetFeature::Air) continue;
            if (std::fabs(e->x - x) <= 62.0f) {
                if (IsPuncturableVehicle(e->enemyId)) {
                    e->OnTakeDamage(world, e->maxHp + e->helmetHp + e->shieldHp,
                                    DamageType::TrueDamage);
                    BattleEventBus::Instance().EmitSfx("snd_mouse_explode", 0.85f);
                    OnDamaged(world, 900.0f);
                    if (!alive) return;
                } else if (e->enemyId == "suv_mouse") {
                    e->OnTakeDamage(world, e->maxHp + e->helmetHp + e->shieldHp,
                                    DamageType::TrueDamage);
                    BattleEventBus::Instance().EmitSfx("snd_mouse_explode", 0.85f);
                    OnDamaged(world, 5.0f);
                    if (!alive) return;
                } else if (e->enemyId == "tire_mouse" && e->state != EnemyState::Dig) {
                    e->state = EnemyState::Dig;
                }
            }
            if (CanHitNormal(world, *e) && std::fabs(e->x - x) <= 72.0f) {
                hasEnemy = true;
            }
        }
        if (!hasEnemy) {
            attackTimer = 0;
            stabbed_ = false;
            state = CardState::Idle;
            return;
        }
        const int effFlash = isSlowdown ? 10 : 5;
        const int windup = 6 * effFlash;
        const int curCycle = std::max(windup + 1, cycle > 0 ? cycle : 72);
        if (attackTimer < curCycle - windup) {
            ++attackTimer;
            stabbed_ = false;
            state = CardState::Idle;
        } else if (attackTimer < curCycle) {
            ++attackTimer;
            state = CardState::Attack;
            if (!stabbed_ && attackTimer >= curCycle - 15) {
                stabbed_ = true;
                OnAttack(world);
            }
        } else {
            if (!stabbed_) {
                OnAttack(world);
            }
            attackTimer = 0;
            stabbed_ = false;
            state = CardState::Idle;
        }
    }

    void OnAttack(BattleWorld& world) override {
        const int stunChance = (shape >= 2) ? 20 : 10;
        const bool procStun = (world.NextRandomInt(1, 100) <= stunChance);
        bool hitAny = false;
        const float dmg = (atk > 0.0f) ? atk : 30.0f;
        for (const auto& up : world.GetEnemies()) {
            EnemyBase* e = up.get();
            if (!e || !e->alive || e->hp <= 0.0f || e->gridRow != gridRow) continue;
            if (!CanHitNormal(world, *e)) continue;
            if (std::fabs(e->x - x) <= 72.0f) {
                e->OnTakeDamage(world, dmg, DamageType::Lobbed);
                if (procStun && !IsFreezeStunImmuneEnemy(*e) && e->stunTimer < 180) {
                    e->stunTimer = 180;
                    e->isStun = true;
                    BattleEventBus::Instance().EmitVfx("spr_mouse_stun", e->x, e->y - 36.0f, 1.5f, 35);
                }
                hitAny = true;
            }
        }
        if (hitAny) {
            BattleEventBus::Instance().EmitSfx("snd_hit1", 0.55f);
        }
    }

private:
    static bool IsPuncturableVehicle(const std::string& eid) {
        return eid == "engineering_vehicle_mouse" || eid == "garbage_track_mouse" ||
               eid == "landmine_vehicle_mouse" || eid == "hazelnut_cannon_mouse" ||
               eid == "snail_mouse" || eid == "trojan_horse";
    }

    bool stabbed_ = false;
};

// 28. nut_frier (坚果爆炒机 / 橡子搅拌机 / 松塔爆破机)
class NutFrierCard : public CardBase {
public:
    void OnCreate(BattleWorld& world) override {
        CardBase::OnCreate(world);
        spriteName = ShapeSuffixSprite("spr_nut_frier", shape, 2);
    }

    void OnStep(BattleWorld& world) override {
        if (world.IsPaused()) return;
        if (!StepCardStatusAndCheckCanAct(*this, world)) return;

        if (!HasForwardTarget(world)) {
            attackTimer = 0;
            shotMask_ = 0;
            state = CardState::Idle;
            return;
        }
        const int effFlash = isSlowdown ? 10 : 5;
        const int windup = 8 * effFlash;
        const int curCycle = std::max(windup + 1, cycle > 0 ? cycle : 90);
        if (attackTimer < curCycle - windup) {
            ++attackTimer;
            shotMask_ = 0;
            state = CardState::Idle;
        } else if (attackTimer < curCycle) {
            ++attackTimer;
            state = CardState::Attack;
            if ((shotMask_ & 1) == 0 && attackTimer >= curCycle - 3 * effFlash) {
                shotMask_ |= 1;
                FireFiveWayFan(world);
            }
            if (shape >= 2 && (shotMask_ & 2) == 0 && attackTimer >= curCycle - 2 * effFlash) {
                shotMask_ |= 2;
                FireFiveWayFan(world);
            }
        } else {
            if ((shotMask_ & 1) == 0) {
                FireFiveWayFan(world);
            }
            if (shape >= 2 && (shotMask_ & 2) == 0) {
                FireFiveWayFan(world);
            }
            attackTimer = 0;
            shotMask_ = 0;
            state = CardState::Idle;
        }
    }

    void OnAttack(BattleWorld& world) override {
        if (!HasForwardTarget(world)) return;

        FireFiveWayFan(world);
        if (shape >= 2) {
            FireFiveWayFan(world);
        }
    }

private:
    bool HasForwardTarget(BattleWorld& world) const {
        for (const auto& up : world.GetEnemies()) {
            const EnemyBase* e = up.get();
            if (!e || !e->alive || e->hp <= 0.0f || !CanHitNormal(world, *e)) continue;
            if (e->gridCol >= gridCol) {
                return true;
            }
        }
        return false;
    }

    void FireFiveWayFan(BattleWorld& world) {
        struct FanRay { float oy; float vx; float vy; bool sameRowOnly; };
        // Upstream obj_nut_frier/Other_11.gml: x + 40, drawY + (-65, -95, -95, -45, -45); drawY = y + 22.
        static constexpr std::array<FanRay, 5> kFan{{
            {-43.0f, 8.0f,  0.0f, true},
            {-73.0f, 6.0f, -2.5f, false},
            {-73.0f, 4.0f, -4.0f, false},
            {-23.0f, 6.0f,  2.5f, false},
            {-23.0f, 4.0f,  4.0f, false},
        }};
        const float dmg = (atk > 0.0f) ? atk : 7.0f;
        for (const auto& r : kFan) {
            PendingBulletInit cfg{};
            cfg.shape = shape;
            cfg.vx = r.vx;
            cfg.vy = r.vy;
            cfg.rowRestricted = r.sameRowOnly;
            SpawnConfiguredBullet(world, "p4b_bullet_nut",
                                  x + 40.0f, y + r.oy, gridRow, dmg, DamageType::Normal, cfg);
        }
        BattleEventBus::Instance().EmitSfx("snd_shot", 0.65f);
    }

    int shotMask_ = 0;
};

// 29. roast_lizard_pult (烤蜥蜴投手 / 坚果蜥蜴投手 / 花椒蜥蜴投手)
class RoastLizardPultCard : public CardBase {
public:
    void OnCreate(BattleWorld& world) override {
        CardBase::OnCreate(world);
        spriteName = ShapeSuffixSprite("spr_roast_lizard_pult", shape, 2);
    }

    void OnStep(BattleWorld& world) override {
        if (world.IsPaused()) return;
        if (!StepCardStatusAndCheckCanAct(*this, world)) return;

        if (!HasThreeLaneTarget(world)) {
            attackTimer = 0;
            shotMask_ = 0;
            state = CardState::Idle;
            return;
        }
        const int effFlash = isSlowdown ? 10 : 5;
        const int windup = 9 * effFlash;
        const int curCycle = std::max(windup + 1, cycle > 0 ? cycle : 120);
        if (attackTimer < curCycle - windup) {
            ++attackTimer;
            shotMask_ = 0;
            state = CardState::Idle;
        } else if (attackTimer < curCycle) {
            ++attackTimer;
            state = CardState::Attack;
            if ((shotMask_ & 1) == 0 && attackTimer >= curCycle - 15) {
                shotMask_ |= 1;
                LobThreeLaneVolley(world, false);
            }
            if (shape >= 1 && (shotMask_ & 2) == 0 && attackTimer >= curCycle - 5) {
                shotMask_ |= 2;
                LobThreeLaneVolley(world, shape == 1);
            }
        } else {
            if ((shotMask_ & 1) == 0) {
                LobThreeLaneVolley(world, false);
            }
            if (shape >= 1 && (shotMask_ & 2) == 0) {
                LobThreeLaneVolley(world, shape == 1);
            }
            attackTimer = 0;
            shotMask_ = 0;
            state = CardState::Idle;
        }
    }

    void OnAttack(BattleWorld& world) override {
        if (!LobThreeLaneVolley(world, false)) return;
        if (shape >= 1) {
            LobThreeLaneVolley(world, shape == 1);
        }
    }

private:
    bool HasThreeLaneTarget(BattleWorld& world) const {
        for (const auto& up : world.GetEnemies()) {
            const EnemyBase* e = up.get();
            if (!e || !e->alive || e->hp <= 0.0f) continue;
            if (!CanHitThrow(world, *e)) continue;
            if (std::abs(e->gridRow - gridRow) <= 1 && e->gridCol >= gridCol) {
                return true;
            }
        }
        return false;
    }

    bool LobThreeLaneVolley(BattleWorld& world, bool centerOnly) {
        std::array<EnemyBase*, 3> laneTargets{nullptr, nullptr, nullptr};
        std::array<int, 3> minDist{9999, 9999, 9999};
        bool hasAny = false;
        for (const auto& up : world.GetEnemies()) {
            EnemyBase* e = up.get();
            if (!e || !e->alive || e->hp <= 0.0f) continue;
            if (!CanHitThrow(world, *e)) continue;
            if (std::abs(e->gridRow - gridRow) <= 1 && e->gridCol >= gridCol) {
                const int slot = 1 + (e->gridRow - gridRow);
                const int d = e->gridCol - gridCol;
                if (d < minDist[static_cast<size_t>(slot)]) {
                    minDist[static_cast<size_t>(slot)] = d;
                    laneTargets[static_cast<size_t>(slot)] = e;
                    hasAny = true;
                }
            }
        }
        if (!hasAny) return false;

        const int startSlot = centerOnly ? 1 : 0;
        const int endSlot = centerOnly ? 2 : 3;
        const float dmg = (atk > 0.0f) ? atk : 20.0f;
        for (int i = startSlot; i < endSlot; ++i) {
            EnemyBase* target = laneTargets[static_cast<size_t>(i)];
            if (!target) {
                for (int j = 0; j < 3; ++j) {
                    if (laneTargets[static_cast<size_t>(j)]) {
                        target = laneTargets[static_cast<size_t>(j)];
                        break;
                    }
                }
            }
            int rowOff = i - 1;
            float xOff = 0.0f;
            if ((gridRow == 0 && rowOff == -1) ||
                (gridRow == world.GetRows() - 1 && rowOff == 1)) {
                rowOff = 0;
                xOff = 40.0f;
            }
            const int dstRow = std::clamp(gridRow + rowOff, 0, std::max(0, world.GetRows() - 1));
            float predX = x + 380.0f;
            EntityId tid = kInvalidEntityId;
            if (target) {
                const float dist = std::max(80.0f, target->x - (x - 30.0f + xOff));
                const float flight = std::clamp(30.0f + (dist / 1000.0f) * 45.0f, 30.0f, 75.0f);
                predX = std::max(x, target->x - target->moveSpeed * flight - 45.0f);
                tid = target->id;
            }
            PendingBulletInit cfg{};
            cfg.shape = shape;
            cfg.targetRow = dstRow;
            cfg.targetX = predX;
            cfg.targetEnemyId = tid;
            // Upstream obj_roast_lizard_pult/Other_11.gml: (x - 40 + x_offset, drawY - 110 + rowOff * 116).
            SpawnConfiguredBullet(world, "p4b_bullet_lizard",
                                  x - 40.0f + xOff,
                                  y - 88.0f + static_cast<float>(rowOff) * kGridCellSizeY,
                                  dstRow, dmg, DamageType::Lobbed, cfg);
        }
        BattleEventBus::Instance().EmitSfx("snd_throw", 0.65f);
        return true;
    }

    int shotMask_ = 0;
};

// 30. cactus_sashimi (仙人掌刺身 / 仙人球刺身 / 仙人掌花刺身)
class CactusSashimiCard : public CardBase {
public:
    void OnCreate(BattleWorld& world) override {
        CardBase::OnCreate(world);
        spriteName = ShapeSuffixSprite("spr_cactus_sashimi", shape, 2);
    }

    void OnStep(BattleWorld& world) override {
        if (world.IsPaused()) return;
        if (!StepCardStatusAndCheckCanAct(*this, world)) return;

        if (!HasSpineTarget(world)) {
            attackTimer = 0;
            shotMask_ = 0;
            state = CardState::Idle;
            return;
        }
        const int effFlash = isSlowdown ? 10 : 5;
        const int windup = 9 * effFlash;
        const int curCycle = std::max(windup + 1, cycle > 0 ? cycle : 90);
        if (attackTimer < curCycle - windup) {
            ++attackTimer;
            shotMask_ = 0;
            state = CardState::Idle;
        } else if (attackTimer < curCycle) {
            ++attackTimer;
            state = CardState::Attack;
            if ((shotMask_ & 1) == 0 && attackTimer >= curCycle - 20) {
                shotMask_ |= 1;
                FireSpineVolley(world);
            }
            if (shape >= 2 && (shotMask_ & 2) == 0 && attackTimer >= curCycle - 10) {
                shotMask_ |= 2;
                FireSpineVolley(world);
            }
        } else {
            if ((shotMask_ & 1) == 0) {
                FireSpineVolley(world);
            }
            if (shape >= 2 && (shotMask_ & 2) == 0) {
                FireSpineVolley(world);
            }
            attackTimer = 0;
            shotMask_ = 0;
            state = CardState::Idle;
        }
    }

    void OnAttack(BattleWorld& world) override {
        if (!HasSpineTarget(world)) return;

        FireSpineVolley(world);
        if (shape >= 2) {
            FireSpineVolley(world);
        }
    }

private:
    bool HasSpineTarget(BattleWorld& world) const {
        for (const auto& up : world.GetEnemies()) {
            const EnemyBase* e = up.get();
            if (!e || !e->alive || e->hp <= 0.0f || !CanHitNormal(world, *e)) continue;
            if ((std::abs(e->gridRow - gridRow) <= 1 && e->gridCol >= gridCol) ||
                e->gridRow == gridRow) {
                return true;
            }
        }
        return false;
    }

    void FireSpineVolley(BattleWorld& world) {
        const float dmg = (atk > 0.0f) ? atk : 10.0f;
        // Upstream obj_cactus_sashimi/Other_11.gml: middle_y = drawY - 75 -> y - 53; x +- 40 (-80 at shape 1).
        const float midY = y - 53.0f;

        // 1. Forward middle
        PendingBulletInit midCfg{};
        midCfg.shape = shape;
        midCfg.vx = 8.0f;
        midCfg.targetRow = gridRow;
        SpawnConfiguredBullet(world, "p4b_bullet_cactus", x + 40.0f, midY, gridRow, dmg,
                              DamageType::Normal, midCfg);

        // 2. Rearward left
        PendingBulletInit backCfg{};
        backCfg.shape = shape;
        backCfg.vx = -8.0f;
        backCfg.targetRow = gridRow;
        SpawnConfiguredBullet(world, "p4b_bullet_cactus", x - 40.0f, midY, gridRow, dmg,
                              DamageType::Normal, backCfg);

        // 3. Forward upper row (clamps to gridRow with -20px stagger if at row 0)
        PendingBulletInit upCfg{};
        upCfg.shape = shape;
        upCfg.vx = 8.0f;
        upCfg.targetRow = (gridRow > 0) ? (gridRow - 1) : gridRow;
        SpawnConfiguredBullet(world, "p4b_bullet_cactus",
                              x + ((gridRow > 0) ? 40.0f : 20.0f), midY, gridRow, dmg,
                              DamageType::Normal, upCfg);

        // 4. Forward lower row (clamps to gridRow with -20px stagger if at bottom row)
        const bool hasLower = (gridRow + 1 < world.GetRows());
        PendingBulletInit dnCfg{};
        dnCfg.shape = shape;
        dnCfg.vx = 8.0f;
        dnCfg.targetRow = hasLower ? (gridRow + 1) : gridRow;
        SpawnConfiguredBullet(world, "p4b_bullet_cactus",
                              x + (hasLower ? 40.0f : 20.0f), midY, gridRow, dmg,
                              DamageType::Normal, dnCfg);

        // 5. Shape 1 fires a double rearward spine!
        if (shape == 1) {
            SpawnConfiguredBullet(world, "p4b_bullet_cactus", x - 80.0f, midY, gridRow, dmg,
                                  DamageType::Normal, backCfg);
        }

        BattleEventBus::Instance().EmitSfx("snd_shot", 0.65f);
    }

    int shotMask_ = 0;
};

// 31. parsnip_salad (防风草沙拉 / 蛋黄酱防风草 - 5x5 wind guard + 3x3/5x5 maxHp & heal!)
class ParsnipSaladCard : public CardBase {
public:
    void OnCreate(BattleWorld& world) override {
        CardBase::OnCreate(world);
        spriteName = ShapeSuffixSprite("spr_parsnip_salad", shape, 1);
    }

    void OnStep(BattleWorld& world) override {
        if (world.IsPaused()) return;
        const bool canAct = StepCardStatusAndCheckCanAct(*this, world);
        if (!alive || hp <= 0.0f || !canAct) {
            return;
        }
        SyncMaxHpAura(world);
        const int effFlash = isSlowdown ? 10 : 5;
        const int windup = 13 * effFlash;
        const int curCycle = std::max(windup + 1, cycle > 0 ? cycle : 180);
        if (attackTimer < curCycle - windup) {
            ++attackTimer;
            state = CardState::Idle;
        } else if (attackTimer < curCycle) {
            ++attackTimer;
            state = CardState::Attack;
        } else {
            OnAttack(world);
            attackTimer = 0;
            state = CardState::Idle;
        }
    }

    void OnAttack(BattleWorld& world) override {
        const int boostRad = (shape < 1) ? 1 : 2;
        for (const auto& up : world.GetCards()) {
            CardBase* c = up.get();
            if (!c || !c->alive || c->id == id) continue;
            if (std::abs(c->gridRow - gridRow) <= boostRad &&
                std::abs(c->gridCol - gridCol) <= boostRad) {
                if (c->hp < c->maxHp) {
                    c->hp = std::min(c->maxHp, c->hp + 10.0f);
                    BattleEventBus::Instance().EmitVfx("spr_card_heal_effect", c->x, c->y + 30.0f, 1.5f, 50);
                }
            }
        }
    }

    void OnDestroy(BattleWorld& world) override {
        for (const auto& kv : grantedMaxHp_) {
            if (CardBase* c = world.FindCard(kv.first)) {
                c->maxHp = std::max(1.0f, c->maxHp - kv.second);
                if (c->hp > c->maxHp) {
                    c->hp = c->maxHp;
                }
            }
        }
        grantedMaxHp_.clear();
    }

private:
    void SyncMaxHpAura(BattleWorld& world) {
        const int boostRad = (shape < 1) ? 1 : 2;
        const float bonus = std::max(0.0f, atk);
        if (bonus <= 0.0f) return;

        std::unordered_set<EntityId> currentlyInRange;
        for (const auto& up : world.GetCards()) {
            CardBase* c = up.get();
            if (!c || !c->alive || c->id == id) continue;
            if (std::abs(c->gridRow - gridRow) <= boostRad &&
                std::abs(c->gridCol - gridCol) <= boostRad) {
                currentlyInRange.insert(c->id);
                if (grantedMaxHp_.count(c->id) == 0) {
                    c->maxHp += bonus;
                    grantedMaxHp_[c->id] = bonus;
                }
            }
        }
        for (auto it = grantedMaxHp_.begin(); it != grantedMaxHp_.end();) {
            if (currentlyInRange.count(it->first) == 0) {
                if (CardBase* c = world.FindCard(it->first)) {
                    c->maxHp = std::max(1.0f, c->maxHp - it->second);
                    if (c->hp > c->maxHp) {
                        c->hp = c->maxHp;
                    }
                }
                it = grantedMaxHp_.erase(it);
            } else {
                ++it;
            }
        }
    }

    std::unordered_map<EntityId, float> grantedMaxHp_;
};

// Concrete zero-arg wrappers for parameterized bullet classes so FVM_REGISTER_BULLET works cleanly
class OdenHorizBullet final : public OdenFumeBullet {
public:
    OdenHorizBullet() : OdenFumeBullet(Mode::Horiz4) {}
};
class OdenVertBullet final : public OdenFumeBullet {
public:
    OdenVertBullet() : OdenFumeBullet(Mode::Vert4) {}
};
class OdenCrossBullet final : public OdenFumeBullet {
public:
    OdenCrossBullet() : OdenFumeBullet(Mode::FullCross) {}
};
class DragonBurnZoneBullet final : public LingeringBurnZoneBullet {
public:
    DragonBurnZoneBullet() : LingeringBurnZoneBullet(false) {}
};
class LanternBurnZoneBullet final : public LingeringBurnZoneBullet {
public:
    LanternBurnZoneBullet() : LingeringBurnZoneBullet(true) {}
};
class KingNormalBunBullet final : public KingBunBullet {
public:
    KingNormalBunBullet() : KingBunBullet(false, false) {}
};
class KingIceBunBullet final : public KingBunBullet {
public:
    KingIceBunBullet() : KingBunBullet(true, false) {}
};
class KingNormalBunVertBullet final : public KingBunBullet {
public:
    KingNormalBunVertBullet() : KingBunBullet(false, true) {}
};
class KingIceBunVertBullet final : public KingBunBullet {
public:
    KingIceBunVertBullet() : KingBunBullet(true, true) {}
};
class StarfishSpreadBullet final : public AngledSpreadBullet {
public:
    StarfishSpreadBullet() : AngledSpreadBullet(false) {}
};
class NutFrierSpreadBullet final : public AngledSpreadBullet {
public:
    NutFrierSpreadBullet() : AngledSpreadBullet(true) {}
};
class SugarBallSplashBullet final : public SplashPultBullet {
public:
    SugarBallSplashBullet() : SplashPultBullet(false) {}
};
class RoastLizardSplashBullet final : public SplashPultBullet {
public:
    RoastLizardSplashBullet() : SplashPultBullet(true) {}
};

// ===========================================================================
// Static Factory Registrations (19 p4b_bullet_* projectiles + all 31 cards)
// ===========================================================================

FVM_REGISTER_BULLET("p4b_bullet_oden_horiz", OdenHorizBullet);
FVM_REGISTER_BULLET("p4b_bullet_oden_vert", OdenVertBullet);
FVM_REGISTER_BULLET("p4b_bullet_oden_cross", OdenCrossBullet);
FVM_REGISTER_BULLET("p4b_bullet_dragon_burn", DragonBurnZoneBullet);
FVM_REGISTER_BULLET("p4b_bullet_lantern_burn", LanternBurnZoneBullet);
FVM_REGISTER_BULLET("p4b_bullet_durian_spike", DurianSpikeZoneBullet);
FVM_REGISTER_BULLET("p4b_bullet_bull_charge", BullChargeBullet);
FVM_REGISTER_BULLET("p4b_bullet_king_bun", KingNormalBunBullet);
FVM_REGISTER_BULLET("p4b_bullet_king_ice_bun", KingIceBunBullet);
FVM_REGISTER_BULLET("p4b_bullet_king_bun_vert", KingNormalBunVertBullet);
FVM_REGISTER_BULLET("p4b_bullet_king_ice_bun_vert", KingIceBunVertBullet);
FVM_REGISTER_BULLET("p4b_bullet_tanghulu", TanghuluHomingBullet);
FVM_REGISTER_BULLET("p4b_bullet_beef_hotpot", BeefHotpotSteamBullet);
FVM_REGISTER_BULLET("p4b_bullet_spicy_pot", SpicyPotWaveBullet);
FVM_REGISTER_BULLET("p4b_bullet_pan_bun", PanFriedLobBullet);
FVM_REGISTER_BULLET("p4b_bullet_pan_sizzle", PanFriedSizzleBullet);
FVM_REGISTER_BULLET("p4b_bullet_starfish", StarfishSpreadBullet);
FVM_REGISTER_BULLET("p4b_bullet_curry_shell", CurryLobsterShellBullet);
FVM_REGISTER_BULLET("p4b_bullet_sugar_ball", SugarBallSplashBullet);
FVM_REGISTER_BULLET("p4b_bullet_pizza", PizzaBuzzsawBullet);
FVM_REGISTER_BULLET("p4b_bullet_nut", NutFrierSpreadBullet);
FVM_REGISTER_BULLET("p4b_bullet_lizard", RoastLizardSplashBullet);
FVM_REGISTER_BULLET("p4b_bullet_cactus", CactusSpineBullet);

FVM_REGISTER_CARD("oden_pot", OdenPotCard);
FVM_REGISTER_CARD("cotton_candy", CottonCandyCard);
FVM_REGISTER_CARD("dragon_fruit", DragonFruitCard);
FVM_REGISTER_CARD("durian", DurianCard);
FVM_REGISTER_CARD("pineapple_explosive_bread", PineappleExplosiveBreadCard);
FVM_REGISTER_CARD("ice_cream", IceCreamCard);
FVM_REGISTER_CARD("lightning_baguette", LightningBaguetteCard);
FVM_REGISTER_CARD("bull_firework", BullFireworkCard);
FVM_REGISTER_CARD("magic_chicken", MagicChickenCard);
FVM_REGISTER_CARD("xinjiang_fried_noodles", XinjiangFriedNoodlesCard);
FVM_REGISTER_CARD("king_long_bao", KingLongBaoCard);
FVM_REGISTER_CARD("king_triple_long_bao", KingTripleLongBaoCard);
FVM_REGISTER_CARD("chili_powder", ChiliPowderCard);
FVM_REGISTER_CARD("tang_hu_lu", TangHuLuCard);
FVM_REGISTER_CARD("beef_hotpot", BeefHotpotCard);
FVM_REGISTER_CARD("spicy_pot", SpicyPotCard);
FVM_REGISTER_CARD("pan_fried_bun", PanFriedBunCard);
FVM_REGISTER_CARD("coal_starfish", CoalStarfishCard);
FVM_REGISTER_CARD("curry_lobster_cannon", CurryLobsterCannonCard);
FVM_REGISTER_CARD("soda_bubble", SodaBubbleCard);
FVM_REGISTER_CARD("horseshoe_crab_bread", HorseshoeCrabBreadCard);
FVM_REGISTER_CARD("sugar_ball_pult", SugarBallPultCard);
FVM_REGISTER_CARD("pizza_oven", PizzaOvenCard);
FVM_REGISTER_CARD("fruit_tart", FruitTartCard);
FVM_REGISTER_CARD("rabbit_lantern", RabbitLanternCard);
FVM_REGISTER_CARD("delicacy_firework", DelicacyFireworkCard);
FVM_REGISTER_CARD("sugar_roxburghii", SugarRoxburghiiCard);
FVM_REGISTER_CARD("nut_frier", NutFrierCard);
FVM_REGISTER_CARD("roast_lizard_pult", RoastLizardPultCard);
FVM_REGISTER_CARD("cactus_sashimi", CactusSashimiCard);
FVM_REGISTER_CARD("parsnip_salad", ParsnipSaladCard);

} // namespace

void RegisterPhase4CardsB() {
    auto& reg = BehaviorRegistry::Instance();

    // Idempotent explicit anchor (in addition to FVM_REGISTER_* static initializers above)
    reg.RegisterBullet("p4b_bullet_oden_horiz", []() { return std::make_unique<OdenHorizBullet>(); });
    reg.RegisterBullet("p4b_bullet_oden_vert", []() { return std::make_unique<OdenVertBullet>(); });
    reg.RegisterBullet("p4b_bullet_oden_cross", []() { return std::make_unique<OdenCrossBullet>(); });
    reg.RegisterBullet("p4b_bullet_dragon_burn", []() { return std::make_unique<DragonBurnZoneBullet>(); });
    reg.RegisterBullet("p4b_bullet_lantern_burn", []() { return std::make_unique<LanternBurnZoneBullet>(); });
    reg.RegisterBullet("p4b_bullet_durian_spike", []() { return std::make_unique<DurianSpikeZoneBullet>(); });
    reg.RegisterBullet("p4b_bullet_bull_charge", []() { return std::make_unique<BullChargeBullet>(); });
    reg.RegisterBullet("p4b_bullet_king_bun", []() { return std::make_unique<KingNormalBunBullet>(); });
    reg.RegisterBullet("p4b_bullet_king_ice_bun", []() { return std::make_unique<KingIceBunBullet>(); });
    reg.RegisterBullet("p4b_bullet_king_bun_vert", []() { return std::make_unique<KingNormalBunVertBullet>(); });
    reg.RegisterBullet("p4b_bullet_king_ice_bun_vert", []() { return std::make_unique<KingIceBunVertBullet>(); });
    reg.RegisterBullet("p4b_bullet_tanghulu", []() { return std::make_unique<TanghuluHomingBullet>(); });
    reg.RegisterBullet("p4b_bullet_beef_hotpot", []() { return std::make_unique<BeefHotpotSteamBullet>(); });
    reg.RegisterBullet("p4b_bullet_spicy_pot", []() { return std::make_unique<SpicyPotWaveBullet>(); });
    reg.RegisterBullet("p4b_bullet_pan_bun", []() { return std::make_unique<PanFriedLobBullet>(); });
    reg.RegisterBullet("p4b_bullet_pan_sizzle", []() { return std::make_unique<PanFriedSizzleBullet>(); });
    reg.RegisterBullet("p4b_bullet_starfish", []() { return std::make_unique<StarfishSpreadBullet>(); });
    reg.RegisterBullet("p4b_bullet_curry_shell", []() { return std::make_unique<CurryLobsterShellBullet>(); });
    reg.RegisterBullet("p4b_bullet_sugar_ball", []() { return std::make_unique<SugarBallSplashBullet>(); });
    reg.RegisterBullet("p4b_bullet_pizza", []() { return std::make_unique<PizzaBuzzsawBullet>(); });
    reg.RegisterBullet("p4b_bullet_nut", []() { return std::make_unique<NutFrierSpreadBullet>(); });
    reg.RegisterBullet("p4b_bullet_lizard", []() { return std::make_unique<RoastLizardSplashBullet>(); });
    reg.RegisterBullet("p4b_bullet_cactus", []() { return std::make_unique<CactusSpineBullet>(); });

    reg.RegisterCard("oden_pot", []() { return std::make_unique<OdenPotCard>(); });
    reg.RegisterCard("cotton_candy", []() { return std::make_unique<CottonCandyCard>(); });
    reg.RegisterCard("dragon_fruit", []() { return std::make_unique<DragonFruitCard>(); });
    reg.RegisterCard("durian", []() { return std::make_unique<DurianCard>(); });
    reg.RegisterCard("pineapple_explosive_bread", []() { return std::make_unique<PineappleExplosiveBreadCard>(); });
    reg.RegisterCard("ice_cream", []() { return std::make_unique<IceCreamCard>(); });
    reg.RegisterCard("lightning_baguette", []() { return std::make_unique<LightningBaguetteCard>(); });
    reg.RegisterCard("bull_firework", []() { return std::make_unique<BullFireworkCard>(); });
    reg.RegisterCard("magic_chicken", []() { return std::make_unique<MagicChickenCard>(); });
    reg.RegisterCard("xinjiang_fried_noodles", []() { return std::make_unique<XinjiangFriedNoodlesCard>(); });
    reg.RegisterCard("king_long_bao", []() { return std::make_unique<KingLongBaoCard>(); });
    reg.RegisterCard("king_triple_long_bao", []() { return std::make_unique<KingTripleLongBaoCard>(); });
    reg.RegisterCard("chili_powder", []() { return std::make_unique<ChiliPowderCard>(); });
    reg.RegisterCard("tang_hu_lu", []() { return std::make_unique<TangHuLuCard>(); });
    reg.RegisterCard("beef_hotpot", []() { return std::make_unique<BeefHotpotCard>(); });
    reg.RegisterCard("spicy_pot", []() { return std::make_unique<SpicyPotCard>(); });
    reg.RegisterCard("pan_fried_bun", []() { return std::make_unique<PanFriedBunCard>(); });
    reg.RegisterCard("coal_starfish", []() { return std::make_unique<CoalStarfishCard>(); });
    reg.RegisterCard("curry_lobster_cannon", []() { return std::make_unique<CurryLobsterCannonCard>(); });
    reg.RegisterCard("soda_bubble", []() { return std::make_unique<SodaBubbleCard>(); });
    reg.RegisterCard("horseshoe_crab_bread", []() { return std::make_unique<HorseshoeCrabBreadCard>(); });
    reg.RegisterCard("sugar_ball_pult", []() { return std::make_unique<SugarBallPultCard>(); });
    reg.RegisterCard("pizza_oven", []() { return std::make_unique<PizzaOvenCard>(); });
    reg.RegisterCard("fruit_tart", []() { return std::make_unique<FruitTartCard>(); });
    reg.RegisterCard("rabbit_lantern", []() { return std::make_unique<RabbitLanternCard>(); });
    reg.RegisterCard("delicacy_firework", []() { return std::make_unique<DelicacyFireworkCard>(); });
    reg.RegisterCard("sugar_roxburghii", []() { return std::make_unique<SugarRoxburghiiCard>(); });
    reg.RegisterCard("nut_frier", []() { return std::make_unique<NutFrierCard>(); });
    reg.RegisterCard("roast_lizard_pult", []() { return std::make_unique<RoastLizardPultCard>(); });
    reg.RegisterCard("cactus_sashimi", []() { return std::make_unique<CactusSashimiCard>(); });
    reg.RegisterCard("parsnip_salad", []() { return std::make_unique<ParsnipSaladCard>(); });
}

} // namespace fvm
