#include "game/cards/volcanic/Phase4CardsA.h"

#include "game/core/BattleEventBus.h"
#include "game/core/BattleWorld.h"
#include "game/core/BehaviorRegistry.h"
#include "game/systems/SpriteAnimSystem.h"

#include <algorithm>
#include <cmath>
#include <string>
#include <unordered_set>
#include <vector>

namespace fvm {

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

// ==================== Shared Helpers ====================

const char* SelectShapeSprite(const char* s0, const char* s1, const char* s2, int shape) {
    if (shape >= 2 && s2 != nullptr && s2[0] != '\0') {
        return s2;
    }
    if (shape == 1 && s1 != nullptr && s1[0] != '\0') {
        return s1;
    }
    return s0;
}

bool IsBrazierCard(const CardBase& c) {
    return c.cardId == "brazier" || c.cardId == "brazier_taurus";
}

// Mirrors obj_bullet_parent :: bullet_apply_atk_bonus (fruit_tart damage aura).
void ApplyFruitTartBonusIfNeeded(BattleWorld& world, BulletBase& b) {
    if (!b.usesAtkBonus || b.atkModified) {
        return;
    }
    float bestMultiplier = -1.0f;
    for (const auto& up : world.GetCards()) {
        const CardBase* c = up.get();
        if (!c || !c->alive || c->cardId != "fruit_tart") {
            continue;
        }
        const bool covers =
            (c->gridRow == b.row && ((c->shape <= 0 && c->x >= b.x) || c->shape == 1)) ||
            (std::abs(c->gridRow - b.row) <= 1 && c->shape >= 2);
        if (covers && c->atk > bestMultiplier) {
            bestMultiplier = c->atk;
        }
    }
    if (bestMultiplier > 0.0f) {
        b.damage *= bestMultiplier;
        b.atkModified = true;
    }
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

bool IsVehicleEnemyId(const std::string& id) {
    return id == "engineering_vehicle_mouse" ||
           id == "garbage_track_mouse" ||
           id == "landmine_vehicle_mouse" ||
           id == "hazelnut_cannon_mouse" ||
           id == "snail_mouse" ||
           id == "suv_mouse" ||
           id == "trojan_horse";
}

bool IsFanImmuneAirEnemy(const EnemyBase& e) {
    if (e.isBoss) {
        return true;
    }
    return e.enemyId == "bat_mouse" ||
           e.enemyId == "baron_bats" ||
           e.enemyId == "olaf_mouse" ||
           e.enemyId == "ice_giant_mouse" ||
           e.enemyId == "elsa_mouse" ||
           e.enemyId == "ice_giant_mouse_ice_spike" ||
           e.enemyId == "aircraft_carrier" ||
           e.enemyId == "machine_bomb_mouse" ||
           e.enemyId == "paratrooper_mouse_shield" ||
           e.enemyId == "undersea_submarine" ||
           e.enemyId == "undersea_submarine_1" ||
           e.enemyId == "undersea_submarine_2" ||
           e.enemyId == "irritable_jack_rock" ||
           e.enemyId == "travel_record_moon" ||
           e.enemyId == "beverage_skill_1_bullet";
}

bool RowMatchesTerrain(const BattleWorld& world, int col, int rowA, int rowB) {
    if (!world.IsInsideGrid(col, rowA) || !world.IsInsideGrid(col, rowB)) {
        return false;
    }
    const int checkCol = std::clamp(col, 0, std::max(0, world.GetCols() - 1));
    const GridCell* a = world.GetCell(checkCol, rowA);
    const GridCell* b = world.GetCell(checkCol, rowB);
    if (!a || !b) {
        return false;
    }
    if (b->terrain == TerrainType::Blocked || b->terrain == TerrainType::Void) {
        return false;
    }
    const bool waterA = (a->terrain == TerrainType::Water);
    const bool waterB = (b->terrain == TerrainType::Water);
    return waterA == waterB;
}

// Moves an enemy to an adjacent compatible lane (cat_box / cat_chest scare mechanic).
void ScareEnemyToAdjacentRow(BattleWorld& world, EnemyBase& e, int refCol) {
    if (e.isBoss || e.feature == TargetFeature::Air || e.scareTimer > 0) {
        return;
    }
    e.scareTimer = 30;
    e.isScare = true;
    e.targetCardId = kInvalidEntityId;
    e.state = EnemyState::Normal;

    const int rows = world.GetRows();
    if (rows <= 1) {
        return;
    }
    const int curRow = e.gridRow;
    const bool canUp = (curRow > 0) && RowMatchesTerrain(world, refCol, curRow, curRow - 1);
    const bool canDown = (curRow + 1 < rows) && RowMatchesTerrain(world, refCol, curRow, curRow + 1);

    int nextRow = curRow;
    if (canUp && canDown) {
        nextRow = (world.NextRandomInt(1, 100) > 50) ? (curRow + 1) : (curRow - 1);
    } else if (canDown) {
        nextRow = curRow + 1;
    } else if (canUp) {
        nextRow = curRow - 1;
    }
    if (nextRow != curRow) {
        e.gridRow = nextRow;
        e.y = world.GridToWorld(0, nextRow).y;
    }
}

void ClearLaddersInRowOrCol(BattleWorld& world, int targetRow, int targetCol, int colRadius) {
    for (int r = 0; r < world.GetRows(); ++r) {
        for (int c = 0; c < world.GetCols(); ++c) {
            const bool matchRow = (targetRow >= 0 && r == targetRow);
            const bool matchCol = (targetCol >= 0 && std::abs(c - targetCol) <= colRadius);
            if (matchRow || matchCol) {
                if (GridCell* cell = world.GetCellMutable(c, r)) {
                    cell->hasLadder = false;
                }
            }
        }
    }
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

EnemyBase* FindTakoyakiPriorityTarget(BattleWorld& world, int homeRow, float originX) {
    EnemyBase* rightClose = nullptr;
    EnemyBase* leftmostAir = nullptr;
    EnemyBase* leftmostAny = nullptr;

    for (const auto& up : world.GetEnemies()) {
        EnemyBase* e = up.get();
        if (!e || !e->alive || e->hp <= 0.0f) {
            continue;
        }
        if (e->feature == TargetFeature::Underground || e->state == EnemyState::Dig ||
            IsSubmergedDiver(world, *e) || IsStealthedGhost(world, *e)) {
            continue;
        }
        if (e->gridRow == homeRow && e->x >= originX && e->x <= originX + 150.0f) {
            if (!rightClose || e->hp > rightClose->hp) {
                rightClose = e;
            }
        }
        if (e->feature == TargetFeature::Air) {
            if (!leftmostAir || e->x < leftmostAir->x) {
                leftmostAir = e;
            }
        }
        if (!leftmostAny || e->x < leftmostAny->x ||
            (std::fabs(e->x - leftmostAny->x) < 1.0f && e->hp > leftmostAny->hp)) {
            leftmostAny = e;
        }
    }
    if (rightClose) return rightClose;
    if (leftmostAir) return leftmostAir;
    return leftmostAny;
}

// ==================== Custom Projectiles (p4a_bullet_*) ====================

// 1. Horizontal straight bullet with brazier ignition & cherry_pudding bounce
class P4aHorizontalStraightBullet : public BulletBase {
public:
    P4aHorizontalStraightBullet(const char* spr, float vxInit, DamageType dmgType,
                                bool twoStageIce, const char* hitEffectSpr)
        : initSpr_(spr), initVx_(vxInit), initType_(dmgType),
          twoStageIce_(twoStageIce), hitEffectSpr_(hitEffectSpr) {}

    void OnCreate(BattleWorld& /*world*/) override {
        spriteName = initSpr_;
        moveSpeed = std::fabs(initVx_);
        vx = initVx_;
        vy = 0.0f;
        damageType = initType_;
        collidesEnemy = true;
        collidesObstacle = true;
        collidesBrazier = true;
        collidesBounce = true;
        maxBurn = twoStageIce_ ? 2 : 1;
        burnDamageLevel = twoStageIce_ ? 2 : 1;
        SpriteAnimSystem::SetBulletVisualTransform(
            id, (vx < 0.0f) ? kPi : 0.0f, 1.0f, 1.0f);
    }

    void OnStep(BattleWorld& world) override {
        BulletBase::OnStep(world);
        if (alive) {
            SpriteAnimSystem::SetBulletVisualTransform(
                id, (vx < 0.0f) ? kPi : 0.0f, 1.0f, 1.0f);
        }
    }

    void OnHitEnemy(BattleWorld& world, EnemyBase& enemy) override {
        const bool iceHit = (damageType == DamageType::Ice);
        BulletBase::OnHitEnemy(world, enemy);
        if (iceHit && IsSlowdownImmuneEnemy(enemy)) {
            enemy.iceTimer = 0;
            enemy.isSlowdown = false;
        }
        const bool onFire = (damageType == DamageType::Fire);
        BattleEventBus::Instance().EmitSfx(onFire ? "snd_fire_hit" : "snd_hit1", 0.55f);
        if (onFire) {
            BattleEventBus::Instance().EmitVfx("spr_fire_bullet_effect", x + 16.0f, y, 1.5f, 25);
        } else if (twoStageIce_ && burnt == 1) {
            BattleEventBus::Instance().EmitVfx("spr_xiaolongbao_bullet_effect", x, y, 1.5f, 12);
        } else if (hitEffectSpr_ != nullptr && hitEffectSpr_[0] != '\0') {
            BattleEventBus::Instance().EmitVfx(
                hitEffectSpr_, x, y, 1.5f, iceHit ? 20 : 12);
        }
    }

private:
    const char* initSpr_;
    float initVx_;
    DamageType initType_;
    bool twoStageIce_;
    const char* hitEffectSpr_;
};

class P4aXiaolongbaoBullet final : public P4aHorizontalStraightBullet {
public:
    P4aXiaolongbaoBullet()
        : P4aHorizontalStraightBullet("spr_xiaolongbao_bullet", 9.0f, DamageType::Normal,
                                      false, "spr_xiaolongbao_bullet_effect") {}
};

class P4aIcelongbaoBullet final : public P4aHorizontalStraightBullet {
public:
    P4aIcelongbaoBullet()
        : P4aHorizontalStraightBullet("spr_icelongbao_bullet", 9.0f, DamageType::Ice,
                                      true, "spr_icelongbao_bullet_effect") {}
};

class P4aWaterpipeRightBullet final : public P4aHorizontalStraightBullet {
public:
    P4aWaterpipeRightBullet()
        : P4aHorizontalStraightBullet("spr_waterpipe_bullet", 8.5f, DamageType::Normal,
                                      false, "spr_waterpipe_bullet_effect") {}
};

class P4aWaterpipeLeftBullet final : public P4aHorizontalStraightBullet {
public:
    P4aWaterpipeLeftBullet()
        : P4aHorizontalStraightBullet("spr_waterpipe_bullet", -8.5f, DamageType::Normal,
                                      false, "spr_waterpipe_bullet_effect") {}
};

// 2. Vertical straight bullet for triple_long_bao & triple_ice_long_bao
class P4aVerticalStraightBullet : public BulletBase {
public:
    P4aVerticalStraightBullet(const char* spr, float vyInit, DamageType dmgType, bool twoStageIce)
        : initSpr_(spr), initVy_(vyInit), initType_(dmgType), twoStageIce_(twoStageIce) {}

    void OnCreate(BattleWorld& world) override {
        spriteName = initSpr_;
        moveSpeed = std::fabs(initVy_);
        vx = 0.0f;
        vy = initVy_;
        damageType = initType_;
        collidesBrazier = true;
        collidesBounce = true;
        maxBurn = twoStageIce_ ? 2 : 1;
        burnDamageLevel = twoStageIce_ ? 2 : 1;
        const int initRow = (world.GetRows() > 0) ? std::clamp(row, 0, world.GetRows() - 1) : 0;
        const float laneY = (world.GetRows() > 0) ? world.GridToWorld(0, initRow).y : (y + 53.0f);
        const GridCoord gc = world.WorldToGrid(x, laneY);
        col_ = gc.col;
        SpriteAnimSystem::SetBulletVisualTransform(
            id, (vy > 0.0f) ? (kPi * 0.5f) : (-kPi * 0.5f), 1.0f, 1.0f);
    }

    void OnStep(BattleWorld& world) override {
        if (world.IsPaused() || !alive) {
            return;
        }
        ++timer;
        y += vy;

        const GridCoord gc = world.WorldToGrid(x, y + 40.0f);
        if (gc.valid) {
            row = gc.row;
            col_ = gc.col;
            for (const auto& up : world.GetCards()) {
                const CardBase* c = up.get();
                if (!c || !c->alive || c->gridCol != col_ || c->gridRow != gc.row) {
                    continue;
                }
                if (collidesBrazier && burnt < maxBurn && IsBrazierCard(*c) &&
                    brazierVisited.count(c->id) == 0) {
                    brazierVisited.insert(c->id);
                    ++burnt;
                    const float mult = (c->atk > 1.0f) ? c->atk : 2.0f;
                    if (twoStageIce_) {
                        if (burnt == 1) {
                            damageType = DamageType::Normal;
                            spriteName = "spr_xiaolongbao_bullet";
                        } else {
                            damage *= mult;
                            damageType = DamageType::Fire;
                            spriteName = "spr_fire_bullet";
                        }
                    } else {
                        damage *= mult;
                        damageType = DamageType::Fire;
                        spriteName = "spr_fire_bullet";
                    }
                    BattleEventBus::Instance().EmitSfx("snd_bullet_burnt", 0.65f);
                } else if (collidesBounce && !bounced && c->cardId == "cherry_pudding") {
                    vy = -vy;
                    const float bonus = (c->atk > 0.0f) ? c->atk : ((c->shape >= 2) ? 4.0f : 3.0f);
                    damage += bonus;
                    bounced = true;
                }
            }
        }
        SpriteAnimSystem::SetBulletVisualTransform(
            id, (vy > 0.0f) ? (kPi * 0.5f) : (-kPi * 0.5f), 1.0f, 1.0f);

        // Column collision across rows
        EnemyBase* hit = nullptr;
        for (const auto& up : world.GetEnemies()) {
            EnemyBase* e = up.get();
            if (!e || !e->alive || e->hp <= 0.0f || !CanHitNormal(world, *e, false)) {
                continue;
            }
            if (std::fabs(e->x - x) <= 54.0f && std::fabs((e->y - 40.0f) - y) <= 58.0f) {
                hit = e;
                break;
            }
        }
        if (hit) {
            const bool iceHit = (damageType == DamageType::Ice);
            hit->OnTakeDamage(world, damage, damageType);
            if (iceHit && IsSlowdownImmuneEnemy(*hit)) {
                hit->iceTimer = 0;
                hit->isSlowdown = false;
            }
            const bool onFire = (damageType == DamageType::Fire);
            BattleEventBus::Instance().EmitSfx(onFire ? "snd_fire_hit" : "snd_hit1", 0.55f);
            BattleEventBus::Instance().EmitVfx(
                onFire ? "spr_fire_bullet_effect"
                       : (damageType == DamageType::Ice ? "spr_icelongbao_bullet_effect"
                                                        : "spr_xiaolongbao_bullet_effect"),
                x, y, 1.5f, onFire ? 25 : (damageType == DamageType::Ice ? 20 : 12));
            alive = false;
            return;
        }

        if (x > 2200.0f || x < 0.0f || y > 1200.0f || y < -200.0f) {
            alive = false;
        }
    }

private:
    const char* initSpr_;
    float initVy_;
    DamageType initType_;
    bool twoStageIce_;
    int col_ = 0;
};

class P4aXlbUpBullet final : public P4aVerticalStraightBullet {
public:
    P4aXlbUpBullet() : P4aVerticalStraightBullet("spr_xiaolongbao_bullet", -8.5f, DamageType::Normal, false) {}
};
class P4aXlbDownBullet final : public P4aVerticalStraightBullet {
public:
    P4aXlbDownBullet() : P4aVerticalStraightBullet("spr_xiaolongbao_bullet", 8.5f, DamageType::Normal, false) {}
};
class P4aIceUpBullet final : public P4aVerticalStraightBullet {
public:
    P4aIceUpBullet() : P4aVerticalStraightBullet("spr_icelongbao_bullet", -8.5f, DamageType::Ice, true) {}
};
class P4aIceDownBullet final : public P4aVerticalStraightBullet {
public:
    P4aIceDownBullet() : P4aVerticalStraightBullet("spr_icelongbao_bullet", 8.5f, DamageType::Ice, true) {}
};

// 3. Takoyaki homing boomerang dart (obj_takoyaki_bullet)
class P4aTakoyakiBulletBase : public BulletBase {
public:
    explicit P4aTakoyakiBulletBase(int startDelayFrames) : delayFrames_(startDelayFrames) {}

    void OnCreate(BattleWorld& world) override {
        spriteName = "spr_takoyaki_bullet";
        moveSpeed = 10.0f;
        vx = 10.0f;
        vy = 0.0f;
        damageType = DamageType::Normal;
        targetType = TargetFeature::Air;
        originX_ = x;
        if (EnemyBase* t = FindTakoyakiPriorityTarget(world, row, originX_)) {
            targetId_ = t->id;
        }
        SpriteAnimSystem::SetBulletVisualTransform(id, 0.0f, 1.0f, 1.0f);
    }

    void OnStep(BattleWorld& world) override {
        if (world.IsPaused() || !alive) {
            return;
        }
        if (delayFrames_ > 0) {
            --delayFrames_;
            return;
        }
        ++timer;
        // Upstream obj_takoyaki_bullet/Step_0.gml: image_angle = -timer * 6
        SpriteAnimSystem::SetBulletVisualTransform(
            id, 6.0f * static_cast<float>(timer) * kDegToRad, 1.0f, 1.0f);

        EnemyBase* target = (targetId_ != kInvalidEntityId) ? world.FindEnemy(targetId_) : nullptr;
        if (!target || !target->alive || target->hp <= 0.0f ||
            target->feature == TargetFeature::Underground || target->state == EnemyState::Dig ||
            IsSubmergedDiver(world, *target) || IsStealthedGhost(world, *target)) {
            target = FindTakoyakiPriorityTarget(world, row, originX_);
            targetId_ = target ? target->id : kInvalidEntityId;
        } else {
            // Re-evaluate higher-priority target (right cell threat or air enemy)
            EnemyBase* prio = FindTakoyakiPriorityTarget(world, row, originX_);
            if (prio && prio->id != target->id &&
                (prio->feature == TargetFeature::Air || prio->x < target->x)) {
                target = prio;
                targetId_ = prio->id;
            }
        }

        if (target) {
            const float dx = target->x - x;
            const float dy = (target->y - 53.0f) - y;
            const float dist = std::sqrt(dx * dx + dy * dy);
            if (dist <= 46.0f) {
                target->OnTakeDamage(world, damage, DamageType::Normal);
                BattleEventBus::Instance().EmitSfx("snd_hit1", 0.55f);
                BattleEventBus::Instance().EmitVfx("spr_takoyaki_bullet_effect", x, y, 1.2f, 6);
                alive = false;
                return;
            }
            vx = (dx / dist) * moveSpeed;
            vy = (dy / dist) * moveSpeed;
        }

        x += vx;
        y += vy;

        if (x > 2200.0f || y > 1200.0f || x < -200.0f || y < -200.0f) {
            alive = false;
        }
    }

private:
    int delayFrames_ = 0;
    float originX_ = 0.0f;
    EntityId targetId_ = kInvalidEntityId;
};

class P4aTakoyakiBullet final : public P4aTakoyakiBulletBase {
public:
    P4aTakoyakiBullet() : P4aTakoyakiBulletBase(0) {}
};

class P4aTakoyakiDelayedBullet final : public P4aTakoyakiBulletBase {
public:
    P4aTakoyakiDelayedBullet() : P4aTakoyakiBulletBase(6) {}
};

// 4 & 5. Egg Boiler Pult & Ice Egg Boiler Pult lobbed splash projectiles
class P4aEggBoilerBulletBase : public BulletBase {
public:
    P4aEggBoilerBulletBase(const char* spr, const char* effectSpr, bool applyChill,
                           float splashRatio, float splashRadius, int rowRadius)
        : initSpr_(spr), effectSpr_(effectSpr), applyChill_(applyChill),
          splashRatio_(splashRatio), splashRadius_(splashRadius), rowRadius_(rowRadius) {}

    void OnCreate(BattleWorld& world) override {
        spriteName = initSpr_;
        damageType = DamageType::Lobbed;
        usesAtkBonus = true;
        moveSpeed = 9.0f;
        startX_ = x;
        startY_ = y;

        EnemyBase* target = FindNearestRowTarget(world, row, x - 20.0f, 1400.0f, true);
        if (target) {
            const float rawDist = std::max(60.0f, target->x - startX_);
            flightFrames_ = std::clamp(30.0f + (rawDist / 1000.0f) * 45.0f, 30.0f, 75.0f);
            const float predicted = target->x - target->moveSpeed * flightFrames_ * 0.45f;
            targetX_ = std::max(startX_ + 15.0f, predicted);
        } else {
            flightFrames_ = 48.0f;
            targetX_ = startX_ + 480.0f;
        }
        elapsed_ = 0.0f;
        SpriteAnimSystem::SetBulletVisualTransform(id, 45.0f * kDegToRad, 1.0f, 1.0f);
    }

    void OnStep(BattleWorld& world) override {
        if (world.IsPaused() || !alive) {
            return;
        }
        ++timer;
        const float gmlAngle = -45.0f - 5.0f * static_cast<float>(timer);
        SpriteAnimSystem::SetBulletVisualTransform(id, -gmlAngle * kDegToRad, 1.0f, 1.0f);
        ApplyFruitTartBonusIfNeeded(world, *this);

        elapsed_ += 1.0f;
        const float t = std::clamp(elapsed_ / flightFrames_, 0.0f, 1.0f);
        x = startX_ + (targetX_ - startX_) * t;
        const float impactBaseY = world.GridToWorld(0, row).y - 45.0f;
        const float linearY = startY_ + (impactBaseY - startY_) * t;
        const float arc = 4.0f * 135.0f * t * (1.0f - t);
        y = linearY - arc;

        EnemyBase* hit = nullptr;
        for (const auto& up : world.GetEnemies()) {
            EnemyBase* e = up.get();
            if (!e || !e->alive || e->hp <= 0.0f || e->gridRow != row) {
                continue;
            }
            if (!CanHitThrow(world, *e)) {
                continue;
            }
            if (std::fabs(e->x - x) <= 48.0f) {
                if (!hit || e->x < hit->x) {
                    hit = e;
                }
            }
        }
        if (hit) {
            Explode(world, hit);
            return;
        }
        if (elapsed_ >= flightFrames_) {
            Explode(world, nullptr);
        }
    }

private:
    void Explode(BattleWorld& world, EnemyBase* primary) {
        const float cx = primary ? primary->x : x;
        const float cy = primary ? primary->y : world.GridToWorld(0, row).y;
        const EntityId primaryId = primary ? primary->id : kInvalidEntityId;

        if (primary) {
            primary->OnTakeDamage(world, damage, DamageType::Lobbed);
            if (applyChill_ && !IsSlowdownImmuneEnemy(*primary)) {
                primary->iceTimer = std::max(primary->iceTimer, 600);
                primary->isSlowdown = true;
            }
        }

        const float splashDmg = damage * splashRatio_;
        for (EnemyBase* other : world.FindEnemiesInRadius(cx, cy, splashRadius_)) {
            if (!other || !other->alive || other->hp <= 0.0f || other->id == primaryId) {
                continue;
            }
            if (std::abs(other->gridRow - row) > rowRadius_) {
                continue;
            }
            if (!CanHitThrow(world, *other)) {
                continue;
            }
            other->OnTakeDamage(world, splashDmg, DamageType::Lobbed);
            if (applyChill_ && !IsSlowdownImmuneEnemy(*other)) {
                other->iceTimer = std::max(other->iceTimer, 600);
                other->isSlowdown = true;
            }
        }

        BattleEventBus::Instance().EmitSfx("snd_egg_bullet", 0.7f);
        BattleEventBus::Instance().EmitVfx(
            effectSpr_, cx, cy, 1.7f, applyChill_ ? 24 : 18);
        alive = false;
    }

    const char* initSpr_;
    const char* effectSpr_;
    bool applyChill_;
    float splashRatio_;
    float splashRadius_;
    int rowRadius_;
    float startX_ = 0.0f;
    float startY_ = 0.0f;
    float targetX_ = 0.0f;
    float flightFrames_ = 45.0f;
    float elapsed_ = 0.0f;
};

class P4aEggBulletS0 final : public P4aEggBoilerBulletBase {
public:
    P4aEggBulletS0()
        : P4aEggBoilerBulletBase("spr_eggboilerpult_bullet", "spr_eggboilerpult_bullet_effect",
                                 false, 0.5f, 200.0f, 1) {}
};

class P4aEggBulletS2 final : public P4aEggBoilerBulletBase {
public:
    P4aEggBulletS2()
        : P4aEggBoilerBulletBase("spr_eggboilerpult_bullet_2", "spr_eggboilerpult_bullet_effect",
                                 false, 0.5f, 200.0f, 1) {}
};

class P4aIceEggBulletS0 final : public P4aEggBoilerBulletBase {
public:
    P4aIceEggBulletS0()
        : P4aEggBoilerBulletBase("spr_iceeggboilerpult_bullet", "spr_iceeggboilerpult_bullet_effect",
                                 true, 0.50f, 200.0f, 1) {}
};

class P4aIceEggBulletS2 final : public P4aEggBoilerBulletBase {
public:
    P4aIceEggBulletS2()
        : P4aEggBoilerBulletBase("spr_iceeggboilerpult_bullet", "spr_iceeggboilerpult_bullet_effect",
                                 true, 0.50f, 350.0f, 2) {}
};

// 6 & 10. Anti-air / ground dual-altitude projectile (obj_sausage_bullet & obj_hotdogcannon_bullet)
class P4aDualAltitudeBullet : public BulletBase {
public:
    P4aDualAltitudeBullet(const char* spr, const char* effectSpr, bool antiAirMode, bool applyChill)
        : initSpr_(spr), effectSpr_(effectSpr), antiAirMode_(antiAirMode), applyChill_(applyChill) {}

    void OnCreate(BattleWorld& /*world*/) override {
        spriteName = initSpr_;
        moveSpeed = 8.5f;
        vx = 8.5f;
        vy = 0.0f;
        damageType = applyChill_ ? DamageType::Ice : DamageType::Normal;
        targetType = antiAirMode_ ? TargetFeature::Air : TargetFeature::Land;
        // Upstream obj_sausage/obj_hotdog_cannon: ground y = drawY - 65, air target_y = drawY - 125 (-60px).
        targetY_ = antiAirMode_ ? (y - 60.0f) : y;
    }

    void OnUpdateMovement(BattleWorld& /*world*/) override {
        float dy = 0.0f;
        x += vx;
        if (antiAirMode_ && y > targetY_) {
            const float nextY = std::max(targetY_, y - 5.0f);
            dy = nextY - y;
            y = nextY;
        }
        SpriteAnimSystem::SetBulletVisualTransform(id, std::atan2(dy, vx), 1.0f, 1.0f);
    }

    void OnStep(BattleWorld& world) override {
        if (world.IsPaused() || !alive) {
            return;
        }
        ++timer;
        OnUpdateMovement(world);

        EnemyBase* hit = nullptr;
        for (const auto& up : world.GetEnemies()) {
            EnemyBase* e = up.get();
            if (!e || !e->alive || e->hp <= 0.0f || e->gridRow != row) {
                continue;
            }
            if (antiAirMode_) {
                if (e->feature != TargetFeature::Air || IsStealthedGhost(world, *e)) {
                    continue;
                }
            } else {
                if (!CanHitNormal(world, *e, false)) {
                    continue;
                }
            }
            if (std::fabs(x - e->x) <= 48.0f) {
                if (!hit || e->x < hit->x) {
                    hit = e;
                }
            }
        }
        if (hit) {
            OnHitEnemy(world, *hit);
            return;
        }
        if (IsOutOfBounds()) {
            alive = false;
        }
    }

    void OnHitEnemy(BattleWorld& world, EnemyBase& enemy) override {
        enemy.OnTakeDamage(world, damage, damageType);
        if (applyChill_) {
            if (IsSlowdownImmuneEnemy(enemy)) {
                enemy.iceTimer = 0;
                enemy.isSlowdown = false;
            } else {
                enemy.iceTimer = std::max(enemy.iceTimer, 600);
                enemy.isSlowdown = true;
            }
        }
        BattleEventBus::Instance().EmitSfx("snd_hit1", 0.55f);
        BattleEventBus::Instance().EmitVfx(effectSpr_, x, y, 1.5f, 12);
        alive = false;
    }

private:
    const char* initSpr_;
    const char* effectSpr_;
    bool antiAirMode_;
    bool applyChill_;
    float targetY_ = 0.0f;
};

class P4aSausageGroundBullet final : public P4aDualAltitudeBullet {
public:
    P4aSausageGroundBullet()
        : P4aDualAltitudeBullet("spr_sausage_bullet", "spr_sausage_bullet_effect", false, false) {}
};

class P4aSausageAirBullet final : public P4aDualAltitudeBullet {
public:
    P4aSausageAirBullet()
        : P4aDualAltitudeBullet("spr_sausage_bullet", "spr_sausage_bullet_effect", true, false) {}
};

class P4aHotdogGroundBullet final : public P4aDualAltitudeBullet {
public:
    P4aHotdogGroundBullet()
        : P4aDualAltitudeBullet("spr_hotdogcannon_bullet", "spr_hotdogcannon_bullet_effect", false, true) {}
};

class P4aHotdogAirBullet final : public P4aDualAltitudeBullet {
public:
    P4aHotdogAirBullet()
        : P4aDualAltitudeBullet("spr_hotdogcannon_bullet", "spr_hotdogcannon_bullet_effect", true, true) {}
};

// 7. Chocolate Pult lobbed stun projectile (obj_chocolatepult_bullet: single-target hit + 4s/7s stun on large, hits water/submerged enemies)
class P4aChocolatePultBulletBase : public BulletBase {
public:
    P4aChocolatePultBulletBase(bool isLarge, int stunFrames)
        : isLarge_(isLarge), stunFrames_(stunFrames) {}

    void OnCreate(BattleWorld& world) override {
        spriteName = isLarge_ ? "spr_chocolatepult_bullet_large" : "spr_chocolatepult_bullet_normal";
        damageType = DamageType::Lobbed;
        usesAtkBonus = true;
        collidesEnemy = false;
        startX_ = x;
        startY_ = y;

        EnemyBase* target = FindNearestRowTarget(world, row, x - 20.0f, 1400.0f, true);
        if (target) {
            targetId_ = target->id;
            const float rawDist = std::max(60.0f, target->x - startX_);
            flightFrames_ = std::clamp(30.0f + (rawDist / 1000.0f) * 45.0f, 30.0f, 75.0f);
            targetX_ = std::max(startX_ + 15.0f, target->x - target->moveSpeed * flightFrames_ * 0.45f);
        } else {
            flightFrames_ = 45.0f;
            targetX_ = startX_ + 460.0f;
        }
        elapsed_ = 0.0f;
        SpriteAnimSystem::SetBulletVisualTransform(id, -45.0f * kDegToRad, 1.0f, 1.0f);
    }

    void OnStep(BattleWorld& world) override {
        if (world.IsPaused() || !alive) {
            return;
        }
        ++timer;
        const float gmlAngle = 45.0f - 2.0f * static_cast<float>(timer);
        SpriteAnimSystem::SetBulletVisualTransform(id, -gmlAngle * kDegToRad, 1.0f, 1.0f);
        ApplyFruitTartBonusIfNeeded(world, *this);

        if (targetId_ != kInvalidEntityId) {
            if (EnemyBase* live = world.FindEnemy(targetId_)) {
                if (live->alive && live->hp > 0.0f && live->gridRow == row &&
                    CanHitThrow(world, *live)) {
                    targetX_ = std::max(startX_ + 15.0f, live->x);
                }
            }
        }

        elapsed_ += 1.0f;
        const float t = std::clamp(elapsed_ / flightFrames_, 0.0f, 1.0f);
        x = startX_ + (targetX_ - startX_) * t;
        const float impactBaseY = world.GridToWorld(0, row).y - 45.0f;
        const float linearY = startY_ + (impactBaseY - startY_) * t;
        const float arc = 4.0f * 120.0f * t * (1.0f - t);
        y = linearY - arc;

        EnemyBase* hit = nullptr;
        for (const auto& up : world.GetEnemies()) {
            EnemyBase* e = up.get();
            if (!e || !e->alive || e->hp <= 0.0f || e->gridRow != row) {
                continue;
            }
            if (!CanHitThrow(world, *e)) {
                continue;
            }
            if (std::fabs(e->x - x) <= 50.0f) {
                if (!hit || e->x < hit->x) {
                    hit = e;
                }
            }
        }
        if (hit) {
            HitPrimary(world, *hit);
            return;
        }
        if (elapsed_ >= flightFrames_) {
            BattleEventBus::Instance().EmitVfx(
                "spr_chocolatepult_bullet_effect", x, world.GridToWorld(0, row).y, 1.2f, 12);
            alive = false;
        }
    }

private:
    void HitPrimary(BattleWorld& world, EnemyBase& enemy) {
        enemy.OnTakeDamage(world, damage, DamageType::Lobbed);
        if (isLarge_) {
            if (!IsFreezeStunImmuneEnemy(enemy) && enemy.alive && enemy.hp > 0.0f) {
                enemy.stunTimer = std::max(enemy.stunTimer, stunFrames_);
                enemy.isStun = true;
            }
            BattleEventBus::Instance().EmitVfx("spr_mouse_stick", enemy.x, enemy.y, 1.5f, 36);
        } else {
            BattleEventBus::Instance().EmitVfx("spr_chocolatepult_bullet_effect", enemy.x, enemy.y, 1.2f, 12);
        }
        BattleEventBus::Instance().EmitSfx("snd_hit2", 0.6f);
        alive = false;
    }

    bool isLarge_;
    int stunFrames_;
    EntityId targetId_ = kInvalidEntityId;
    float startX_ = 0.0f;
    float startY_ = 0.0f;
    float targetX_ = 0.0f;
    float flightFrames_ = 45.0f;
    float elapsed_ = 0.0f;
};

class P4aChocoNormalS0 final : public P4aChocolatePultBulletBase {
public:
    P4aChocoNormalS0() : P4aChocolatePultBulletBase(false, 0) {}
};
class P4aChocoNormalS1 final : public P4aChocolatePultBulletBase {
public:
    P4aChocoNormalS1() : P4aChocolatePultBulletBase(false, 0) {}
};
class P4aChocoLargeS0 final : public P4aChocolatePultBulletBase {
public:
    P4aChocoLargeS0() : P4aChocolatePultBulletBase(true, 240) {}
};
class P4aChocoLargeS1 final : public P4aChocolatePultBulletBase {
public:
    P4aChocoLargeS1() : P4aChocolatePultBulletBase(true, 420) {}
};

// 8. Chocolate Cannon vertical launch + 3x3 AoE shell at column 8 (obj_chocolatecannon_bullet)
class P4aChocolateCannonBullet final : public BulletBase {
public:
    void OnCreate(BattleWorld& world) override {
        spriteName = "spr_chocolatecannon_bullet";
        damageType = DamageType::Ash;
        usesAtkBonus = false;
        collidesEnemy = false;
        dropping_ = false;

        // Upstream obj_chocolate_cannon/Other_11.gml: shell always drops onto column 8 of its row.
        const int targetCol = std::min(8, std::max(0, world.GetCols() - 1));
        const WorldPos defaultTarget = world.GridToWorld(targetCol, row);
        targetX_ = defaultTarget.x;
        targetY_ = defaultTarget.y;
        SpriteAnimSystem::SetBulletVisualTransform(id, 0.0f, 1.0f, 1.0f);
    }

    void OnStep(BattleWorld& world) override {
        if (world.IsPaused() || !alive) {
            return;
        }
        ++timer;
        if (!dropping_) {
            SpriteAnimSystem::SetBulletVisualTransform(id, 0.0f, 1.0f, 1.0f);
            y -= 18.0f;
            if (y <= -140.0f) {
                dropping_ = true;
                x = targetX_;
                y = -140.0f;
                SpriteAnimSystem::SetBulletVisualTransform(id, 0.0f, 1.0f, -1.0f);
            }
        } else {
            SpriteAnimSystem::SetBulletVisualTransform(id, 0.0f, 1.0f, -1.0f);
            y += 22.0f;
            if (y >= targetY_ - 12.0f) {
                const float dmg = (damage > 0.0f) ? damage : 900.0f;
                for (const auto& up : world.GetEnemies()) {
                    EnemyBase* e = up.get();
                    if (!e || !e->alive || e->hp <= 0.0f) {
                        continue;
                    }
                    if (BombInBlast(*e, targetX_, row, 200.0f, 1)) {
                        BombHitEnemy(world, *e, dmg);
                    }
                }
                BattleEventBus::Instance().EmitSfx("snd_bullet_explode", 0.9f);
                BattleEventBus::Instance().EmitVfx("spr_chocolatecannon_bullet_effect",
                                                   targetX_, targetY_, 2.0f, 55);
                alive = false;
            }
        }
    }

    bool IsOutOfBounds() const override { return false; }

private:
    bool dropping_ = false;
    float targetX_ = 0.0f;
    float targetY_ = 0.0f;
};

// 9. Tar Sprayer piercing fume projectile with brazier ignition (obj_tarsprayer_bullet)
class P4aTarSprayerBulletBase : public BulletBase {
public:
    explicit P4aTarSprayerBulletBase(int maxCols) : maxCols_(maxCols) {}

    void OnCreate(BattleWorld& /*world*/) override {
        spriteName = "spr_tarsprayer_bullet";
        damageType = DamageType::Pierce;
        moveSpeed = 8.0f;
        vx = 8.0f;
        vy = 0.0f;
        collidesBrazier = true;
        startX_ = x;
    }

    void OnStep(BattleWorld& world) override {
        if (world.IsPaused() || !alive) {
            return;
        }
        ++timer;
        x += vx;

        // Brazier ignition after initial 12-frame spray nozzle expansion (matching upstream timer >= 12)
        if (timer >= 12 && burnt == 0) {
            const int clampedRow =
                (world.GetRows() > 0) ? std::clamp(row, 0, world.GetRows() - 1) : 0;
            const float laneY =
                (world.GetRows() > 0) ? world.GridToWorld(0, clampedRow).y : y;
            const GridCoord gc = world.WorldToGrid(x, laneY);
            if (gc.valid) {
                for (const auto& up : world.GetCards()) {
                    const CardBase* c = up.get();
                    if (c && c->alive && IsBrazierCard(*c) &&
                        c->gridRow == row && c->gridCol == gc.col &&
                        brazierVisited.count(c->id) == 0) {
                        brazierVisited.insert(c->id);
                        burnt = 1;
                        damage *= (c->atk > 1.0f) ? c->atk : 2.0f;
                        damageType = DamageType::Fire;
                        spriteName = "spr_fire_tarsprayer_bullet";
                        BattleEventBus::Instance().EmitSfx("snd_bullet_burnt", 0.65f);
                        break;
                    }
                }
            }
        }

        const float maxTravel = static_cast<float>(maxCols_) * kGridCellSizeX;
        const bool activeHitbox = ((x - startX_) <= maxTravel);
        if (activeHitbox) {
            for (const auto& up : world.GetEnemies()) {
                EnemyBase* e = up.get();
                if (!e || !e->alive || e->hp <= 0.0f || e->gridRow != row) {
                    continue;
                }
                if (!CanHitNormal(world, *e) || hitIds_.count(e->id) > 0) {
                    continue;
                }
                if (std::fabs(e->x - x) <= 46.0f) {
                    hitIds_.insert(e->id);
                    e->OnTakeDamage(world, damage, damageType);
                    BattleEventBus::Instance().EmitSfx(
                        burnt > 0 ? "snd_fire_hit" : "snd_hit1", 0.5f);
                }
            }
        } else if ((x - startX_) > maxTravel + 80.0f) {
            alive = false;
            return;
        }

        if (IsOutOfBounds()) {
            alive = false;
        }
    }

private:
    int maxCols_;
    float startX_ = 0.0f;
    std::unordered_set<EntityId> hitIds_;
};

class P4aTarBulletS0 final : public P4aTarSprayerBulletBase {
public:
    P4aTarBulletS0() : P4aTarSprayerBulletBase(5) {}
};
class P4aTarBulletS1 final : public P4aTarSprayerBulletBase {
public:
    P4aTarBulletS1() : P4aTarSprayerBulletBase(7) {}
};
class P4aTarBulletS2 final : public P4aTarSprayerBulletBase {
public:
    P4aTarBulletS2() : P4aTarSprayerBulletBase(7) {}
};

// ==================== 32 Phase 4 Slice-A Cards ====================

// 1. cat_box (猫猫盒): reactive scare wall sending biters to adjacent lanes
class CatBoxCard final : public CardBase {
public:
    void OnCreate(BattleWorld& world) override {
        CardBase::OnCreate(world);
        UpdateDamageSprite();
        prevHp_ = hp;
    }

    void OnDamaged(BattleWorld& world, float damage) override {
        CardBase::OnDamaged(world, damage);
        UpdateDamageSprite();
    }

    void OnStep(BattleWorld& world) override {
        if (world.IsPaused()) {
            return;
        }
        UpdateDamageSprite();
        if (!StepCardStatusAndCheckCanAct(*this, world)) {
            return;
        }

        bool hasNearbyEnemy = false;
        for (const auto& up : world.GetEnemies()) {
            const EnemyBase* e = up.get();
            if (e && e->alive && e->hp > 0.0f && e->gridRow == gridRow &&
                CanHitNormal(world, *e) &&
                e->x >= x - 35.0f && e->x <= x + kGridCellSizeX * 1.6f) {
                hasNearbyEnemy = true;
                break;
            }
        }

        if (hp < prevHp_ && hasNearbyEnemy && state != CardState::Attack) {
            state = CardState::Attack;
            atkTick_ = 0;
        }
        prevHp_ = hp;

        if (state == CardState::Attack) {
            if (atkTick_ == 20 && hasNearbyEnemy) {
                bool scaredAny = false;
                for (const auto& up : world.GetEnemies()) {
                    EnemyBase* e = up.get();
                    if (e && e->alive && e->hp > 0.0f && e->gridRow == gridRow &&
                        CanHitNormal(world, *e) &&
                        e->x >= x - 35.0f && e->x <= x + kGridCellSizeX * 1.6f) {
                        ScareEnemyToAdjacentRow(world, *e, gridCol);
                        scaredAny = true;
                    }
                }
                if (scaredAny) {
                    BattleEventBus::Instance().EmitSfx("snd_hit2", 0.7f);
                }
            }
            ++atkTick_;
            const int effFlash = isSlowdown ? 10 : 5;
            if (atkTick_ >= 26 * effFlash) {
                atkTick_ = 0;
                state = CardState::Idle;
            }
        }
    }

private:
    void UpdateDamageSprite() {
        if (hp <= 0.33f * maxHp) {
            spriteName = "spr_cat_box_3";
        } else if (hp <= 0.67f * maxHp) {
            spriteName = "spr_cat_box_2";
        } else {
            spriteName = "spr_cat_box_1";
        }
    }

    float prevHp_ = 50.0f;
    int atkTick_ = 0;
};

// 2. large_fire (大火炉): produces 2 flames (shape 0) or 3 flames (shape >= 1)
class LargeFireCard final : public CardBase {
public:
    void OnCreate(BattleWorld& world) override {
        CardBase::OnCreate(world);
        spriteName = SelectShapeSprite("spr_large_fire", "spr_large_fire_1", "spr_large_fire_2", shape);
        if (originCycle <= 0) {
            originCycle = 1500;
            cycle = 1500;
        }
        firstProduced_ = false;
        firstElapsed_ = 0;
    }

    void OnStep(BattleWorld& world) override {
        if (world.IsPaused()) {
            return;
        }
        if (!firstProduced_ && originCycle > 0 && attackTimer >= originCycle - 1) {
            firstProduced_ = true;
        }
        if (!StepCardStatusAndCheckCanAct(*this, world)) {
            return;
        }
        const int flashSpd = isSlowdown ? 12 : 6;
        const int windup = 18 * flashSpd;
        if (!firstProduced_) {
            attackTimer = 0;
            const int totalFirst = 60 + windup;
            ++firstElapsed_;
            if (firstElapsed_ <= 60) {
                state = CardState::Idle;
            } else if (firstElapsed_ <= totalFirst) {
                state = CardState::Attack;
            } else {
                firstProduced_ = true;
                state = CardState::Idle;
                OnAttack(world);
            }
            return;
        }
        const int curCycle = std::max(windup + 1, cycle > 0 ? cycle : 1500);
        if (attackTimer >= curCycle - 1 && state != CardState::Attack) {
            attackTimer = 0;
            state = CardState::Idle;
            OnAttack(world);
            return;
        }
        if (attackTimer < curCycle - windup) {
            ++attackTimer;
            state = CardState::Idle;
        } else if (attackTimer < curCycle) {
            ++attackTimer;
            state = CardState::Attack;
        } else {
            attackTimer = 0;
            state = CardState::Idle;
            OnAttack(world);
        }
    }

    void OnAttack(BattleWorld& world) override {
        const int fp = (flameProduce > 0) ? flameProduce : 25;
        const int flameCount = (shape >= 1) ? 3 : 2;
        for (int i = 0; i < flameCount; ++i) {
            const float offset = static_cast<float>((i - 1) * 18 + world.NextRandomInt(-8, 8));
            world.SpawnFlame(x + offset, y - 44.0f, y + 12.0f, fp);
        }
        flashValue = 130.0f;
    }

private:
    bool firstProduced_ = false;
    int firstElapsed_ = 0;
};

// 3. iron_fishbone (钢鱼刺): heavy spikeweed that punctures 3 vehicles & slows on shape 2
class IronFishboneCard final : public CardBase {
public:
    void OnCreate(BattleWorld& world) override {
        CardBase::OnCreate(world);
        spriteName = SelectShapeSprite("spr_iron_fishbone", "spr_iron_fishbone_1", "spr_iron_fishbone_2", shape);
        if (originCycle <= 0) {
            originCycle = 78;
            cycle = 78;
        }
    }

    void OnStep(BattleWorld& world) override {
        if (world.IsPaused()) {
            return;
        }
        if (!StepCardStatusAndCheckCanAct(*this, world)) {
            return;
        }
        bool hasEnemy = false;
        for (const auto& up : world.GetEnemies()) {
            EnemyBase* e = up.get();
            if (!e || !e->alive || e->hp <= 0.0f || e->gridRow != gridRow) {
                continue;
            }
            if (std::fabs(e->x - x) <= 58.0f && IsVehicleEnemyId(e->enemyId) &&
                puncturedVehicles_.count(e->id) == 0) {
                puncturedVehicles_.insert(e->id);
                e->OnTakeDamage(world, e->maxHp + e->helmetHp + e->shieldHp + 9999.0f,
                                DamageType::TrueDamage);
                BattleEventBus::Instance().EmitSfx("snd_mouse_explode", 0.85f);
                BattleEventBus::Instance().EmitVfx("spr_coke_bomb_explode", e->x, e->y, 1.4f, 28);
                OnDamaged(world, 900.0f);
                if (!alive) {
                    return;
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
        const int windup = 7 * effFlash;
        const int curCycle = std::max(windup + 1, cycle > 0 ? cycle : 78);
        if (attackTimer < curCycle - windup) {
            ++attackTimer;
            stabbed_ = false;
            state = CardState::Idle;
        } else if (attackTimer < curCycle) {
            ++attackTimer;
            state = CardState::Attack;
            if (!stabbed_ && attackTimer >= curCycle - 20) {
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
        const float dmg = (atk > 0.0f) ? atk : 20.0f;
        bool hitAny = false;
        for (const auto& up : world.GetEnemies()) {
            EnemyBase* e = up.get();
            if (!e || !e->alive || e->hp <= 0.0f || e->gridRow != gridRow ||
                !CanHitNormal(world, *e)) {
                continue;
            }
            if (std::fabs(e->x - x) <= 72.0f) {
                e->OnTakeDamage(world, dmg, DamageType::Pierce);
                if (shape >= 2 && !IsSlowdownImmuneEnemy(*e)) {
                    e->iceTimer = std::max(e->iceTimer, 720);
                    e->isSlowdown = true;
                }
                hitAny = true;
            }
        }
        if (hitAny) {
            BattleEventBus::Instance().EmitSfx("snd_hit1", 0.55f);
        }
    }

private:
    std::unordered_set<EntityId> puncturedVehicles_;
    bool stabbed_ = false;
};

// 4. gatlin_long_bao (机枪小笼包): fires 4 buns (shape 0/1) or 6 buns (shape 2)
class GatlinLongBaoCard final : public CardBase {
public:
    void OnCreate(BattleWorld& world) override {
        CardBase::OnCreate(world);
        spriteName = SelectShapeSprite("spr_gatlin_long_bao", "spr_gatlin_long_bao_1", "spr_gatlin_long_bao_2", shape);
    }

    void OnStep(BattleWorld& world) override {
        if (world.IsPaused()) {
            return;
        }
        if (!StepCardStatusAndCheckCanAct(*this, world)) {
            return;
        }
        if (FindNearestRowTarget(world, gridRow, x - 20.0f,
                                 11.0f * kGridCellSizeX, false) == nullptr) {
            attackTimer = 0;
            shotMask_ = 0;
            state = CardState::Idle;
            return;
        }
        const int effFlash = isSlowdown ? 10 : 5;
        const int windup = 12 * effFlash;
        const int curCycle = std::max(windup + 1, cycle > 0 ? cycle : 90);
        if (attackTimer < curCycle - windup) {
            ++attackTimer;
            shotMask_ = 0;
            state = CardState::Idle;
        } else if (attackTimer < curCycle) {
            ++attackTimer;
            state = CardState::Attack;
            if (shape >= 2) {
                static const int kLeads6[5] = {30, 24, 18, 12, 6};
                for (int i = 0; i < 5; ++i) {
                    if ((shotMask_ & (1 << i)) == 0 && attackTimer >= curCycle - kLeads6[i]) {
                        shotMask_ |= (1 << i);
                        FireOne(world);
                    }
                }
            } else {
                static const int kLeads4[3] = {30, 20, 10};
                for (int i = 0; i < 3; ++i) {
                    if ((shotMask_ & (1 << i)) == 0 && attackTimer >= curCycle - kLeads4[i]) {
                        shotMask_ |= (1 << i);
                        FireOne(world);
                    }
                }
            }
        } else {
            const int preCount = (shape >= 2) ? 5 : 3;
            for (int i = 0; i < preCount; ++i) {
                if ((shotMask_ & (1 << i)) == 0) {
                    FireOne(world);
                }
            }
            FireOne(world);
            attackTimer = 0;
            shotMask_ = 0;
            state = CardState::Idle;
        }
    }

    void OnAttack(BattleWorld& world) override {
        if (FindNearestRowTarget(world, gridRow, x - 20.0f, 11.0f * kGridCellSizeX, false) == nullptr) {
            return;
        }
        const int totalShots = (shape >= 2) ? 6 : 4;
        for (int i = 0; i < totalShots; ++i) {
            FireOne(world);
        }
    }

private:
    void FireOne(BattleWorld& world) {
        const float dmg = (atk > 0.0f) ? atk : 10.0f;
        // Upstream obj_gatlin_long_bao/Other_11.gml: (x + 40, drawY - 75); drawY = y + 22 -> y - 53.
        world.SpawnBullet("p4a_bullet_xiaolongbao", x + 40.0f, y - 53.0f, gridRow, dmg, DamageType::Normal);
        BattleEventBus::Instance().EmitSfx("snd_shot", 0.6f);
    }

    int shotMask_ = 0;
};

// 5. rotating_coffee_pot (旋转咖啡喷壶): 3x3 AoE pierce spray (5x5 on shape 2)
class RotatingCoffeePotCard final : public CardBase {
public:
    void OnCreate(BattleWorld& world) override {
        CardBase::OnCreate(world);
        if (world.GetTimeFeature() == LevelTimeFeature::Daytime &&
            awakeBuffTimer <= 0 && shape < 2) {
            state = CardState::Sleep;
        }
        UpdateSprite();
    }

    void OnStep(BattleWorld& world) override {
        if (world.IsPaused()) {
            return;
        }
        const bool canAct = StepCardStatusAndCheckCanAct(*this, world);
        if (!alive) {
            return;
        }
        UpdateSprite();
        if (!canAct) {
            if (state == CardState::Sleep || state == CardState::Awake) {
                attackTimer = 0;
                sprayed_ = false;
                sfxPlayed_ = false;
            }
            return;
        }
        if (!HasTargetInRadius(world)) {
            attackTimer = 0;
            sprayed_ = false;
            sfxPlayed_ = false;
            state = CardState::Idle;
            return;
        }
        // Upstream obj_rotating_coffee_pot/Step_0.gml: flash_speed = 4 during CARD_STATE.ATTACK!
        const int atkFlash = isSlowdown ? 8 : 4;
        const int windup = 13 * atkFlash;
        const int curCycle = std::max(windup + 1, cycle > 0 ? cycle : 120);
        if (attackTimer < curCycle - windup) {
            ++attackTimer;
            sprayed_ = false;
            sfxPlayed_ = false;
            state = CardState::Idle;
        } else if (attackTimer < curCycle) {
            ++attackTimer;
            state = CardState::Attack;
            if (!sfxPlayed_ && attackTimer >= curCycle - 12 * atkFlash) {
                sfxPlayed_ = true;
                BattleEventBus::Instance().EmitSfx("snd_coffee_pot_attack", 0.7f);
            }
            if (!sprayed_ && attackTimer >= curCycle - 8 * atkFlash) {
                sprayed_ = true;
                OnAttack(world);
            }
        } else {
            if (!sprayed_) {
                OnAttack(world);
            }
            attackTimer = 0;
            sprayed_ = false;
            sfxPlayed_ = false;
            state = CardState::Idle;
        }
    }

    void OnAttack(BattleWorld& world) override {
        const float radius = (shape >= 2) ? 350.0f : 220.0f;
        const int rowSpan = (shape >= 2) ? 2 : 1;
        const float dmg = (atk > 0.0f) ? atk : 20.0f;

        bool hitAny = false;
        for (EnemyBase* e : world.FindEnemiesInRadius(x, y, radius)) {
            if (!e || !e->alive || e->hp <= 0.0f || std::abs(e->gridRow - gridRow) > rowSpan) {
                continue;
            }
            if (e->feature == TargetFeature::Underground || e->state == EnemyState::Dig ||
                IsSubmergedDiver(world, *e) || IsStealthedGhost(world, *e)) {
                continue;
            }
            e->OnTakeDamage(world, dmg, DamageType::Pierce);
            hitAny = true;
        }
        if (hitAny) {
            if (!sfxPlayed_) {
                BattleEventBus::Instance().EmitSfx("snd_coffee_pot_attack", 0.7f);
            }
            BattleEventBus::Instance().EmitSfx("snd_hit1", 0.5f);
            flashValue = 90.0f;
        }
    }

private:
    bool HasTargetInRadius(BattleWorld& world) const {
        const float radius = (shape >= 2) ? 350.0f : 220.0f;
        const int rowSpan = (shape >= 2) ? 2 : 1;
        for (EnemyBase* e : world.FindEnemiesInRadius(x, y, radius)) {
            if (!e || !e->alive || e->hp <= 0.0f || std::abs(e->gridRow - gridRow) > rowSpan) {
                continue;
            }
            if (e->feature == TargetFeature::Underground || e->state == EnemyState::Dig ||
                IsSubmergedDiver(world, *e) || IsStealthedGhost(world, *e)) {
                continue;
            }
            return true;
        }
        return false;
    }

    void UpdateSprite() {
        if (state == CardState::Sleep || state == CardState::Awake) {
            spriteName = SelectShapeSprite("spr_rotating_coffee_pot_sleep",
                                           "spr_rotating_coffee_pot_sleep_1",
                                           "spr_rotating_coffee_pot_sleep_2", shape);
        } else {
            spriteName = SelectShapeSprite("spr_rotating_coffee_pot",
                                           "spr_rotating_coffee_pot_1",
                                           "spr_rotating_coffee_pot_2", shape);
        }
    }

    bool sprayed_ = false;
    bool sfxPlayed_ = false;
};

// 6. takoyaki (章鱼烧): throws 2 homing darts (4 darts on shape 2) across entire board
class TakoyakiCard final : public CardBase {
public:
    void OnCreate(BattleWorld& world) override {
        CardBase::OnCreate(world);
        spriteName = SelectShapeSprite("spr_takoyaki", "spr_takoyaki_1", "spr_takoyaki_2", shape);
    }

    void OnStep(BattleWorld& world) override {
        if (world.IsPaused()) {
            return;
        }
        if (!StepCardStatusAndCheckCanAct(*this, world)) {
            return;
        }
        if (FindTakoyakiPriorityTarget(world, gridRow, x) == nullptr) {
            attackTimer = 0;
            threwFirst_ = false;
            state = CardState::Idle;
            return;
        }
        const int effFlash = isSlowdown ? 10 : 5;
        const int windup = 14 * effFlash;
        const int curCycle = std::max(windup + 1, cycle > 0 ? cycle : 150);
        if (attackTimer < curCycle - windup) {
            ++attackTimer;
            threwFirst_ = false;
            state = CardState::Idle;
        } else if (attackTimer < curCycle) {
            ++attackTimer;
            state = CardState::Attack;
            if (!threwFirst_ && attackTimer >= curCycle - 30) {
                threwFirst_ = true;
                ThrowWave(world);
            }
        } else {
            if (!threwFirst_) {
                ThrowWave(world);
            }
            ThrowWave(world);
            attackTimer = 0;
            threwFirst_ = false;
            state = CardState::Idle;
        }
    }

    void OnAttack(BattleWorld& world) override {
        if (FindTakoyakiPriorityTarget(world, gridRow, x) == nullptr) {
            return;
        }
        ThrowWave(world);
        ThrowWave(world);
    }

private:
    void ThrowWave(BattleWorld& world) {
        if (FindTakoyakiPriorityTarget(world, gridRow, x) == nullptr) {
            return;
        }
        const float dmg = (atk > 0.0f) ? atk : 10.0f;
        // Upstream obj_takoyaki/Other_11.gml: (x / x + 40, drawY - 55); drawY = y + 22 -> y - 33.
        world.SpawnBullet("p4a_bullet_takoyaki", x, y - 33.0f, gridRow, dmg, DamageType::Normal);
        if (shape >= 2) {
            world.SpawnBullet("p4a_bullet_takoyaki_delayed", x + 40.0f, y - 33.0f, gridRow, dmg, DamageType::Normal);
        }
        BattleEventBus::Instance().EmitSfx("snd_throw", 0.6f);
    }

    bool threwFirst_ = false;
};

// 7. wine_bottle_bomb (酒瓶炸弹): full-row explosion (row + column cross on shape 2)
class WineBottleBombCard final : public CardBase {
public:
    void OnCreate(BattleWorld& world) override {
        CardBase::OnCreate(world);
        spriteName = SelectShapeSprite("spr_wine_bottle_bomb", "spr_wine_bottle_bomb_1", "spr_wine_bottle_bomb_2", shape);
        invincible = true;
        fuse_ = 40;
    }

    void OnStep(BattleWorld& world) override {
        if (world.IsPaused()) {
            return;
        }
        CardBase::OnStep(world);
        if (!alive) {
            return;
        }
        if (isSlowdown && (world.GetBattleTick() % 2u == 1u)) {
            return;
        }
        --fuse_;
        if (fuse_ <= 0) {
            float dmg = (atk > 0.0f) ? atk : 900.0f;
            if (shape >= 1) {
                dmg *= 1.3f;
            }
            const float fullRow = static_cast<float>(world.GetCols()) * kGridCellSizeX * 2.0f;
            const BombRect rects[2] = {
                BombRect{fullRow, 0},
                BombRect{100.0f, world.GetRows()}};
            const size_t rectCount = (shape >= 2) ? 2u : 1u;
            // Ice-form counter first: interrupt ice_residue Skill2 and clear ice_residue_ball HP.
            for (const auto& up : world.GetEnemies()) {
                EnemyBase* e = up.get();
                if (!e || !e->alive || e->hp <= 0.0f) {
                    continue;
                }
                if (!BombInBlast(*e, x, gridRow, rects, rectCount)) {
                    continue;
                }
                if (e->enemyId == "ice_residue" &&
                    e->spriteName.rfind("spr_ice_residue", 0) == 0 &&
                    e->bossState == BossState::Skill2) {
                    e->timer = 0;
                    e->bossState = BossState::Stun;
                    e->stunTimer = std::max(e->stunTimer, 180);
                    e->isStun = true;
                } else if (e->enemyId == "ice_residue_ball" &&
                           e->spriteName.rfind("spr_ice_residue_ball", 0) == 0) {
                    e->hp = 0.0f;
                }
            }
            for (const auto& up : world.GetEnemies()) {
                EnemyBase* e = up.get();
                if (!e || !e->alive || e->hp <= 0.0f) {
                    continue;
                }
                if (!BombInBlast(*e, x, gridRow, rects, rectCount)) {
                    continue;
                }
                BombHitEnemy(world, *e, dmg);
            }
            ClearLaddersInRowOrCol(world, gridRow, (shape >= 2) ? gridCol : -1, 0);
            BattleEventBus::Instance().EmitSfx("snd_bottle_explode", 0.95f);
            BattleEventBus::Instance().EmitVfx("spr_wine_bottle_bomb_explode", x, y, 2.1f, 35);
            if (shape >= 2) {
                for (int r = 0; r < world.GetRows(); ++r) {
                    if (r != gridRow) {
                        const WorldPos p = world.GridToWorld(gridCol, r);
                        BattleEventBus::Instance().EmitVfx("spr_wine_bottle_bomb_explode", p.x, p.y, 1.7f, 35);
                    }
                }
            }
            alive = false;
        }
    }

private:
    int fuse_ = 40;
};

// 8. egg_boiler_pult (煮蛋器投手): lobbed AoE splash egg (2 eggs per cycle on shape 2)
class EggBoilerPultCard final : public CardBase {
public:
    void OnCreate(BattleWorld& world) override {
        CardBase::OnCreate(world);
        spriteName = SelectShapeSprite("spr_egg_boiler_pult", "spr_egg_boiler_pult_1", "spr_egg_boiler_pult_2", shape);
    }

    void OnStep(BattleWorld& world) override {
        if (world.IsPaused()) {
            return;
        }
        if (!StepCardStatusAndCheckCanAct(*this, world)) {
            return;
        }
        if (FindNearestRowTarget(world, gridRow, x - 20.0f,
                                 11.0f * kGridCellSizeX, true) == nullptr) {
            attackTimer = 0;
            shotMask_ = 0;
            state = CardState::Idle;
            return;
        }
        const int effFlash = isSlowdown ? 10 : 5;
        const int windup = 13 * effFlash;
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
                LobOne(world);
            }
            if (shape >= 2 && (shotMask_ & 2) == 0 && attackTimer >= curCycle - 20) {
                shotMask_ |= 2;
                LobOne(world);
            }
        } else {
            if ((shotMask_ & 1) == 0) {
                LobOne(world);
            }
            if (shape >= 2 && (shotMask_ & 2) == 0) {
                LobOne(world);
            }
            attackTimer = 0;
            shotMask_ = 0;
            state = CardState::Idle;
        }
    }

    void OnAttack(BattleWorld& world) override {
        if (FindNearestRowTarget(world, gridRow, x - 20.0f, 11.0f * kGridCellSizeX, true) == nullptr) {
            return;
        }
        LobOne(world);
        if (shape >= 2) {
            LobOne(world);
        }
    }

private:
    void LobOne(BattleWorld& world) {
        const float fallbackAtk = (shape == 1) ? 65.0f : 50.0f;
        const float dmg = (atk > 0.0f) ? atk : fallbackAtk;
        const char* bid = (shape >= 2) ? "p4a_bullet_egg_s2" : "p4a_bullet_egg_s0";
        // Upstream obj_egg_boiler_pult/Other_11.gml: (x - 40, drawY - 125); drawY = y + 22 -> y - 103.
        world.SpawnBullet(bid, x - 40.0f, y - 103.0f, gridRow, dmg, DamageType::Lobbed);
        BattleEventBus::Instance().EmitSfx("snd_throw", 0.65f);
    }

    int shotMask_ = 0;
};

// 9. double_water_pipe (双向水管): fires forward & backward bursts along lane
class DoubleWaterPipeCard final : public CardBase {
public:
    void OnCreate(BattleWorld& world) override {
        CardBase::OnCreate(world);
        spriteName = SelectShapeSprite("spr_double_water_pipe", "spr_double_water_pipe_1", "spr_double_water_pipe_2", shape);
    }

    void OnStep(BattleWorld& world) override {
        if (world.IsPaused()) {
            return;
        }
        if (!StepCardStatusAndCheckCanAct(*this, world)) {
            return;
        }
        if (!HasLaneTarget(world)) {
            attackTimer = 0;
            shotMask_ = 0;
            state = CardState::Idle;
            return;
        }
        const int effFlash = isSlowdown ? 10 : 5;
        const int windup = 11 * effFlash;
        const int curCycle = std::max(windup + 1, cycle > 0 ? cycle : 90);
        if (attackTimer < curCycle - windup) {
            ++attackTimer;
            shotMask_ = 0;
            state = CardState::Idle;
        } else if (attackTimer < curCycle) {
            ++attackTimer;
            state = CardState::Attack;
            if ((shotMask_ & 1) == 0 && attackTimer >= curCycle - 35) {
                shotMask_ |= 1;
                FireStep(world, 1);
            }
            if ((shotMask_ & 2) == 0 && attackTimer >= curCycle - 20) {
                shotMask_ |= 2;
                FireStep(world, 2);
            }
            if (shape >= 2 && (shotMask_ & 4) == 0 && attackTimer >= curCycle - 5) {
                shotMask_ |= 4;
                FireStep(world, 3);
            }
        } else {
            if ((shotMask_ & 1) == 0) {
                FireStep(world, 1);
            }
            if ((shotMask_ & 2) == 0) {
                FireStep(world, 2);
            }
            if (shape >= 2 && (shotMask_ & 4) == 0) {
                FireStep(world, 3);
            }
            attackTimer = 0;
            shotMask_ = 0;
            state = CardState::Idle;
        }
    }

    void OnAttack(BattleWorld& world) override {
        if (!HasLaneTarget(world)) {
            return;
        }
        FireStep(world, 1);
        FireStep(world, 2);
        if (shape >= 2) {
            FireStep(world, 3);
        }
    }

private:
    bool HasLaneTarget(BattleWorld& world) const {
        for (const auto& up : world.GetEnemies()) {
            const EnemyBase* e = up.get();
            if (e && e->alive && e->hp > 0.0f && e->gridRow == gridRow &&
                CanHitNormal(world, *e)) {
                return true;
            }
        }
        return false;
    }

    // Matches obj_double_water_pipe/Other_11.gml:
    // shape 0 -> 1 forward + 2 backward; shape 1 -> 2 forward + 2 backward; shape 2 -> 3 forward + 3 backward
    void FireStep(BattleWorld& world, int bCount) {
        const float dmg = (atk > 0.0f) ? atk : 10.0f;
        // Upstream obj_double_water_pipe/Other_11.gml: (x +- 40, drawY - 75); drawY = y + 22 -> y - 53.
        if (bCount == 1 || (bCount >= 2 && shape >= 1)) {
            world.SpawnBullet("p4a_bullet_waterpipe_right", x + 40.0f, y - 53.0f, gridRow, dmg, DamageType::Normal);
        }
        world.SpawnBullet("p4a_bullet_waterpipe_left", x - 40.0f, y - 53.0f, gridRow, dmg, DamageType::Normal);
        BattleEventBus::Instance().EmitSfx("snd_shot", 0.6f);
    }

    int shotMask_ = 0;
};

// 10. melon_shield (瓜皮护罩): protective overlay shield + AoE thorns (shape >= 1) + regen & 50% DR (shape 2)
class MelonShieldCard final : public CardBase {
public:
    void OnCreate(BattleWorld& world) override {
        CardBase::OnCreate(world);
        // Promote to Overlay slot if free so Main plants sit safely inside the melon shield!
        if (layer != CardLayer::Overlay) {
            if (GridCell* cell = world.GetCellMutable(gridCol, gridRow)) {
                const int oldIdx = static_cast<int>(layer);
                const int overIdx = static_cast<int>(CardLayer::Overlay);
                if (cell->cardLayers[overIdx] == kInvalidEntityId &&
                    cell->cardLayers[oldIdx] == id) {
                    cell->cardLayers[oldIdx] = kInvalidEntityId;
                    layer = CardLayer::Overlay;
                    cell->cardLayers[overIdx] = id;
                    depth -= 2.0f;
                }
            }
        }
        UpdateDamageSprite();
    }

    void OnStep(BattleWorld& world) override {
        if (world.IsPaused()) {
            return;
        }
        UpdateDamageSprite();
        CardBase::OnStep(world);
        if (!alive || isFrozen || isMedusaStatue) {
            return;
        }

        if (shape >= 2) {
            ++healTick_;
            const int waitFrames = isSlowdown ? 120 : 60;
            if (healTick_ >= waitFrames) {
                healTick_ = 0;
                if (hp < maxHp) {
                    hp = std::min(maxHp, hp + 10.0f);
                    BattleEventBus::Instance().EmitVfx("spr_card_heal_effect", x, y + 18.0f, 1.5f, 50);
                }
            }
        }
    }

    void OnDamaged(BattleWorld& world, float damage) override {
        if (invincible || !alive || damage <= 0.0f) {
            return;
        }
        const float beforeHp = hp;
        CardBase::OnDamaged(world, damage);
        const float lost = std::max(0.0f, beforeHp - hp);

        if (shape >= 1 && lost > 0.0f) {
            ReflectThorns(world, lost);
            if (shape >= 2 && alive && hp > 0.0f) {
                hp = std::min(maxHp, hp + std::round(lost * 0.5f));
            }
        }
        UpdateDamageSprite();
    }

    void OnDestroy(BattleWorld& world) override {
        // Upstream obj_melon_shield/Destroy_0.gml: remaining HP deals 3x3 thorns true damage on destroy/shovel.
        if (shape >= 1 && hp > 0.0f) {
            ReflectThorns(world, hp);
        }
    }

private:
    void ReflectThorns(BattleWorld& world, float thornsDmg) {
        for (EnemyBase* e : world.FindEnemiesInRadius(x, y, 250.0f)) {
            if (e && e->alive && e->hp > 0.0f && std::abs(e->gridRow - gridRow) <= 1) {
                e->OnTakeDamage(world, thornsDmg, DamageType::TrueDamage);
            }
        }
    }

    void UpdateDamageSprite() {
        const int tier = (hp <= 0.33f * maxHp) ? 2 : ((hp <= 0.67f * maxHp) ? 1 : 0);
        if (shape >= 2) {
            static const char* kS2[3] = {
                "spr_melon_shield_2_outer_1", "spr_melon_shield_2_outer_2", "spr_melon_shield_2_outer_3"};
            spriteName = kS2[tier];
        } else if (shape == 1) {
            static const char* kS1[3] = {
                "spr_melon_shield_1_outer_1", "spr_melon_shield_1_outer_2", "spr_melon_shield_1_outer_3"};
            spriteName = kS1[tier];
        } else {
            static const char* kS0[3] = {
                "spr_melon_shield_outer_1", "spr_melon_shield_outer_2", "spr_melon_shield_outer_3"};
            spriteName = kS0[tier];
        }
    }

    int healTick_ = 0;
};

// 11. ice_egg_boiler_pult (冰煮蛋器): freeze-immune lobbed chill-splash catapult
class IceEggBoilerPultCard final : public CardBase {
public:
    void OnCreate(BattleWorld& world) override {
        CardBase::OnCreate(world);
        spriteName = SelectShapeSprite("spr_ice_egg_boiler_pult", "spr_ice_egg_boiler_pult_1",
                                       "spr_ice_egg_boiler_pult_2", shape);
    }

    void OnStep(BattleWorld& world) override {
        iceTimer = 0;
        isSlowdown = false;
        frozenTimer = 0;
        isFrozen = false;
        if (world.IsPaused()) {
            return;
        }
        if (!StepCardStatusAndCheckCanAct(*this, world)) {
            return;
        }
        iceTimer = 0;
        isSlowdown = false;
        frozenTimer = 0;
        isFrozen = false;
        cycle = originCycle;
        if (FindNearestRowTarget(world, gridRow, x - 20.0f,
                                 11.0f * kGridCellSizeX, true) == nullptr) {
            attackTimer = 0;
            lobbed_ = false;
            state = CardState::Idle;
            return;
        }
        const int windup = 13 * 5;
        const int curCycle = std::max(windup + 1, cycle > 0 ? cycle : 150);
        if (attackTimer < curCycle - windup) {
            ++attackTimer;
            lobbed_ = false;
            state = CardState::Idle;
        } else if (attackTimer < curCycle) {
            ++attackTimer;
            state = CardState::Attack;
            if (!lobbed_ && attackTimer >= curCycle - 30) {
                lobbed_ = true;
                LobOne(world);
            }
        } else {
            if (!lobbed_) {
                LobOne(world);
            }
            attackTimer = 0;
            lobbed_ = false;
            state = CardState::Idle;
        }
    }

    void OnAttack(BattleWorld& world) override {
        if (FindNearestRowTarget(world, gridRow, x - 20.0f, 11.0f * kGridCellSizeX, true) == nullptr) {
            return;
        }
        LobOne(world);
    }

private:
    void LobOne(BattleWorld& world) {
        const float dmg = (atk > 0.0f) ? atk : 80.0f;
        const char* bid = (shape >= 2) ? "p4a_bullet_ice_egg_s2" : "p4a_bullet_ice_egg_s0";
        // Upstream obj_ice_egg_boiler_pult/Other_11.gml: (x - 40, drawY - 125); drawY = y + 22 -> y - 103.
        world.SpawnBullet(bid, x - 40.0f, y - 103.0f, gridRow, dmg, DamageType::Lobbed);
        BattleEventBus::Instance().EmitSfx("snd_throw", 0.65f);
    }

    bool lobbed_ = false;
};

// 12. coffee_grounds (咖啡粉): wakes sleeping/frozen cards (1 cell / 3x3 / full board)
class CoffeeGroundsCard final : public CardBase {
public:
    void OnCreate(BattleWorld& world) override {
        CardBase::OnCreate(world);
        spriteName = SelectShapeSprite("spr_coffee_grounds", "spr_coffee_grounds_1", "spr_coffee_grounds_2", shape);
        invincible = true;
    }

    void OnStep(BattleWorld& world) override {
        if (world.IsPaused()) {
            return;
        }
        iceTimer = 0;
        isSlowdown = false;
        frozenTimer = 0;
        isFrozen = false;
        CardBase::OnStep(world);
        if (!alive) {
            return;
        }

        ++activeTicks_;
        if (!applied_) {
            applied_ = true;
            const int buffTicks = std::max(180, originCycle);
            for (const auto& up : world.GetCards()) {
                CardBase* c = up.get();
                if (!c || !c->alive || c->id == id) {
                    continue;
                }
                const bool inRange =
                    (shape == 0 && c->gridRow == gridRow && c->gridCol == gridCol) ||
                    (shape == 1 && std::abs(c->gridRow - gridRow) <= 1 && std::abs(c->gridCol - gridCol) <= 1) ||
                    (shape >= 2);
                if (inRange) {
                    c->awakeBuffTimer += buffTicks;
                    c->flashValue = 100.0f;
                }
            }
            BattleEventBus::Instance().EmitSfx("snd_place2", 0.8f);
        }

        if (activeTicks_ >= 64) {
            alive = false;
        }
    }

private:
    bool applied_ = false;
    int activeTicks_ = 0;
};

// 13. hamburger (汉堡包): devours mice in front, digests in Relax state, leaves poison cloud on shape 2
class HamburgerCard final : public CardBase {
public:
    void OnCreate(BattleWorld& world) override {
        CardBase::OnCreate(world);
        spriteName = SelectShapeSprite("spr_hamburger", "spr_hamburger_1", "spr_hamburger_2", shape);
        chewDuration_ = (originCycle > 120) ? originCycle : 2400;
    }

    void OnStep(BattleWorld& world) override {
        if (world.IsPaused()) {
            return;
        }
        const CardState savedState = state;
        const int savedOriginCycle = originCycle;
        originCycle = 0;
        CardBase::OnStep(world);
        originCycle = savedOriginCycle;
        if (!alive) {
            return;
        }
        if (savedState != CardState::Sleep) {
            state = savedState;
        }

        if (isFrozen || isMedusaStatue || state == CardState::Sleep) {
            return;
        }

        if (state == CardState::Relax) {
            spriteName = SelectShapeSprite("spr_hamburger_eat", "spr_hamburger_eat_1",
                                           "spr_hamburger_eat_2", shape);
            ++relaxTimer_;
            const int targetChew = isSlowdown ? (chewDuration_ * 2) : chewDuration_;
            if (relaxTimer_ >= targetChew) {
                relaxTimer_ = 0;
                biteWindup_ = 0;
                state = CardState::Idle;
                spriteName = SelectShapeSprite("spr_hamburger", "spr_hamburger_1", "spr_hamburger_2", shape);
            }
            return;
        }

        spriteName = SelectShapeSprite("spr_hamburger", "spr_hamburger_1", "spr_hamburger_2", shape);
        const float reach = (shape >= 1) ? (3.5f * kGridCellSizeX + 20.0f) : 200.0f;
        bool hasPrey = false;
        for (const auto& up : world.GetEnemies()) {
            const EnemyBase* e = up.get();
            if (e && e->alive && e->hp > 0.0f && e->gridRow == gridRow &&
                CanHitNormal(world, *e)) {
                const float dx = e->x - x;
                if (dx > -15.0f && dx <= reach) {
                    hasPrey = true;
                    break;
                }
            }
        }

        if (biteWindup_ > 0 || hasPrey) {
            state = CardState::Attack;
            ++biteWindup_;
            const int windupTotal = ((shape >= 1) ? 50 : 80) * (isSlowdown ? 2 : 1);
            if (biteWindup_ == windupTotal / 2) {
                ExecuteChomp(world, reach);
            }
            if (biteWindup_ >= windupTotal) {
                biteWindup_ = 0;
                if (devouredLastChomp_) {
                    devouredLastChomp_ = false;
                    relaxTimer_ = 0;
                    state = CardState::Relax;
                    spriteName = SelectShapeSprite("spr_hamburger_eat", "spr_hamburger_eat_1",
                                                   "spr_hamburger_eat_2", shape);
                } else {
                    state = CardState::Idle;
                    spriteName = SelectShapeSprite("spr_hamburger", "spr_hamburger_1", "spr_hamburger_2", shape);
                }
            }
        } else {
            state = CardState::Idle;
        }
    }

private:
    void ExecuteChomp(BattleWorld& world, float reach) {
        BattleEventBus::Instance().EmitSfx("snd_hamburger_eat", 0.85f);
        const float biteDmg = (atk > 0.0f) ? atk : 25.0f;

        std::vector<EnemyBase*> targets;
        for (const auto& up : world.GetEnemies()) {
            EnemyBase* e = up.get();
            if (e && e->alive && e->hp > 0.0f && e->gridRow == gridRow &&
                CanHitNormal(world, *e)) {
                const float dx = e->x - x;
                if (dx > -15.0f && dx <= reach) {
                    targets.push_back(e);
                }
            }
        }
        std::sort(targets.begin(), targets.end(),
                  [](const EnemyBase* a, const EnemyBase* b) { return a->x < b->x; });

        for (size_t i = 0; i < targets.size(); ++i) {
            EnemyBase* victim = targets[i];
            if (!victim->isBoss && !victim->ashProof) {
                SpriteAnimSystem::NotifyEnemyAshKilled(victim->id);
                victim->hp = 0.0f;
                devouredLastChomp_ = true;
            } else {
                victim->OnTakeDamage(world, biteDmg, DamageType::Pierce);
            }
            if (shape == 0) {
                break; // 0转 eats 1 mouse; 1转/2转 eats all mice in 3.5-cell reach
            }
        }

        // Shape 2 spawns an authentic 3x3 stinky tofu poison cloud 1 cell ahead (obj_hamburger/Other_11.gml).
        if (shape >= 2 && !targets.empty()) {
            const float cloudX = x + kGridCellSizeX;
            world.SpawnBullet("stinkytofupult_bullet_effect", cloudX, y, gridRow,
                              biteDmg, DamageType::Lobbed);
            BattleEventBus::Instance().EmitVfx("spr_stinkytofupult_bullet_effect",
                                               cloudX, y, 1.7f, 75);
        }
    }

    int chewDuration_ = 2400;
    int relaxTimer_ = 0;
    int biteWindup_ = 0;
    bool devouredLastChomp_ = false;
};

// 14. steel_wool (钢丝球): aquatic drag-under instant trap
class SteelWoolCard final : public CardBase {
public:
    void OnCreate(BattleWorld& world) override {
        CardBase::OnCreate(world);
        spriteName = "spr_steel_wool";
        invincible = true;
    }

    void OnStep(BattleWorld& world) override {
        if (world.IsPaused()) {
            return;
        }
        CardBase::OnStep(world);
        if (!alive || isFrozen || isMedusaStatue || state == CardState::Sleep) {
            return;
        }

        EnemyBase* nearest = nullptr;
        for (const auto& up : world.GetEnemies()) {
            EnemyBase* e = up.get();
            if (!e || !e->alive || e->hp <= 0.0f || e->gridRow != gridRow ||
                !CanHitThrow(world, *e)) {
                continue;
            }
            const float dx = e->x - x;
            if (dx > -40.0f && dx <= 121.0f) {
                if (!nearest || e->x < nearest->x) {
                    nearest = e;
                }
            }
        }

        if (grabWindup_ > 0 || nearest != nullptr) {
            if (targetId_ == kInvalidEntityId && nearest) {
                targetId_ = nearest->id;
            }
            state = CardState::Attack;
            ++grabWindup_;
            const int triggerTick = isSlowdown ? 50 : 28;
            if (grabWindup_ >= triggerTick) {
                EnemyBase* victim = (targetId_ != kInvalidEntityId) ? world.FindEnemy(targetId_) : nearest;
                if (!victim || !victim->alive || victim->hp <= 0.0f) {
                    victim = nearest;
                }
                if (victim && victim->alive && victim->hp > 0.0f) {
                    if (!victim->isBoss && !victim->ashProof) {
                        SpriteAnimSystem::NotifyEnemyAshKilled(victim->id);
                        victim->hp = 0.0f;
                    } else {
                        const float dmg = (atk > 0.0f) ? atk : 900.0f;
                        victim->OnTakeDamage(world, dmg, DamageType::Pierce);
                    }
                    BattleEventBus::Instance().EmitSfx("snd_enter_water", 0.9f);
                    BattleEventBus::Instance().EmitVfx("spr_enter_water_effect",
                                                       victim->x, victim->y - 10.0f, 1.8f, 20);
                    alive = false;
                    return;
                }
                grabWindup_ = 0;
                targetId_ = kInvalidEntityId;
                state = CardState::Idle;
            }
        }
    }

private:
    int grabWindup_ = 0;
    EntityId targetId_ = kInvalidEntityId;
};

// 15. wooden_cork (木塞子): plugs volcanic mouse holes on its cell
class WoodenCorkCard final : public CardBase {
public:
    void OnCreate(BattleWorld& world) override {
        CardBase::OnCreate(world);
        spriteName = "spr_wooden_cork";
        PlugHole(world);
        BattleEventBus::Instance().EmitSfx("snd_wooden_cork", 0.85f);
    }

    void OnStep(BattleWorld& world) override {
        if (world.IsPaused()) {
            return;
        }
        iceTimer = 0;
        isSlowdown = false;
        frozenTimer = 0;
        isFrozen = false;
        CardBase::OnStep(world);
        if (!alive) {
            return;
        }
        PlugHole(world);
        ++plugTicks_;
        if (plugTicks_ >= 199) {
            PlugHole(world);
            alive = false;
        }
    }

private:
    void PlugHole(BattleWorld& world) {
        if (GridCell* cell = world.GetCellMutable(gridCol, gridRow)) {
            cell->hasHole = false;
        }
    }

    int plugTicks_ = 0;
};

// 16. sausage (香肠): ground + anti-air dual-altitude shooter
class SausageCard final : public CardBase {
public:
    void OnCreate(BattleWorld& world) override {
        CardBase::OnCreate(world);
        spriteName = "spr_sausage_land";
    }

    void OnStep(BattleWorld& world) override {
        if (world.IsPaused()) {
            return;
        }
        if (!StepCardStatusAndCheckCanAct(*this, world)) {
            return;
        }
        bool hasAir = false;
        bool hasGround = false;
        QueryLaneTargets(world, hasAir, hasGround);
        if (!hasAir && !hasGround) {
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
            FireShot(world, hasAir);
            attackTimer = 0;
            state = CardState::Idle;
        }
    }

    void OnAttack(BattleWorld& world) override {
        bool hasAir = false;
        bool hasGround = false;
        QueryLaneTargets(world, hasAir, hasGround);
        if (!hasAir && !hasGround) {
            return;
        }
        FireShot(world, hasAir);
    }

private:
    void QueryLaneTargets(BattleWorld& world, bool& hasAir, bool& hasGround) const {
        hasAir = false;
        hasGround = false;
        for (const auto& up : world.GetEnemies()) {
            const EnemyBase* e = up.get();
            if (!e || !e->alive || e->hp <= 0.0f || e->gridRow != gridRow) {
                continue;
            }
            if (e->x >= x - 20.0f && e->x <= x + 11.0f * kGridCellSizeX) {
                if (e->feature == TargetFeature::Air) {
                    if (!IsStealthedGhost(world, *e)) {
                        hasAir = true;
                        break;
                    }
                } else if (CanHitNormal(world, *e)) {
                    hasGround = true;
                }
            }
        }
    }

    void FireShot(BattleWorld& world, bool hasAir) {
        const float dmg = (atk > 0.0f) ? atk : 10.0f;
        const char* bid = hasAir ? "p4a_bullet_sausage_air" : "p4a_bullet_sausage_ground";
        // Upstream obj_sausage/Other_11.gml: (x + 40, drawY - 65); drawY = y + 22 -> y - 43.
        world.SpawnBullet(bid, x + 40.0f, y - 43.0f, gridRow, dmg, DamageType::Normal);
        BattleEventBus::Instance().EmitSfx("snd_shot", 0.6f);
    }
};

// 17. oil_lamp (油灯): illuminates volcanic fog & stealth enemies (3x3/5x5 on shape 0, full board on shape 1)
class OilLampCard final : public CardBase {
public:
    void OnCreate(BattleWorld& world) override {
        CardBase::OnCreate(world);
        spriteName = SelectShapeSprite("spr_oil_lamp", "spr_oil_lamp_1", "spr_oil_lamp_1", shape);
    }

    void OnStep(BattleWorld& world) override {
        if (world.IsPaused()) {
            return;
        }
        CardBase::OnStep(world);
        if (!alive || isFrozen || isMedusaStatue) {
            return;
        }
        // Gently warms adjacent chilled/frozen friendly cards within lamp light radius
        const int cellRadius = (shape >= 1) ? 12 : 1;
        for (const auto& up : world.GetCards()) {
            CardBase* c = up.get();
            if (!c || !c->alive || c->id == id) {
                continue;
            }
            if (std::abs(c->gridRow - gridRow) <= cellRadius &&
                std::abs(c->gridCol - gridCol) <= cellRadius) {
                if (c->iceTimer > 0) --c->iceTimer;
                if (c->frozenTimer > 0) --c->frozenTimer;
            }
        }
    }
};

// 18. ventilation_fan (换气扇): blows away fog, sandstorm & air mice; knocks back lane mice on shape >= 1
class VentilationFanCard final : public CardBase {
public:
    void OnCreate(BattleWorld& world) override {
        CardBase::OnCreate(world);
        spriteName = SelectShapeSprite("spr_ventilation_fan", "spr_ventilation_fan_1", "spr_ventilation_fan_2", shape);
        invincible = true;
        if (shape >= 1) {
            hp *= 5.0f;
            maxHp *= 5.0f;
        }
    }

    void OnStep(BattleWorld& world) override {
        if (world.IsPaused()) {
            return;
        }
        iceTimer = 0;
        isSlowdown = false;
        frozenTimer = 0;
        isFrozen = false;
        CardBase::OnStep(world);
        if (!alive) {
            return;
        }

        ++effectTimer_;
        const float maxBoardRightX = world.GridToWorld(world.GetCols(), 0).x;
        const float fanAtk = (atk > 0.0f) ? atk : 50.0f;

        if (effectTimer_ == 20) {
            state = CardState::Attack;
            for (const auto& up : world.GetEnemies()) {
                EnemyBase* e = up.get();
                if (!e || !e->alive || e->hp <= 0.0f) {
                    continue;
                }
                if (IsStealthedGhost(world, *e) ||
                    e->feature == TargetFeature::Underground ||
                    e->state == EnemyState::Dig) {
                    continue;
                }
                if (e->feature == TargetFeature::Air && !IsFanImmuneAirEnemy(*e)) {
                    if (!e->isBoss && !e->ashProof) {
                        SpriteAnimSystem::NotifyEnemyAshKilled(e->id);
                        e->hp = 0.0f;
                    } else {
                        e->OnTakeDamage(world, fanAtk, DamageType::Pierce);
                    }
                } else if (shape >= 2 && e->gridRow == gridRow && !e->isBoss &&
                           CanHitNormal(world, *e)) {
                    e->OnTakeDamage(world, fanAtk * 0.5f, DamageType::Pierce);
                }
            }
        }

        if (effectTimer_ >= 20 && effectTimer_ <= 60) {
            for (const auto& up : world.GetEnemies()) {
                EnemyBase* e = up.get();
                if (!e || !e->alive || e->hp <= 0.0f || e->isBoss) {
                    continue;
                }
                if (IsStealthedGhost(world, *e) ||
                    e->feature == TargetFeature::Underground ||
                    e->state == EnemyState::Dig) {
                    continue;
                }
                if (e->feature == TargetFeature::Air && !IsFanImmuneAirEnemy(*e)) {
                    if (e->x < maxBoardRightX) {
                        e->x += 6.0f;
                    }
                } else if (shape >= 1 && e->gridRow == gridRow && CanHitNormal(world, *e)) {
                    if (e->x < maxBoardRightX) {
                        e->x += 4.0f;
                    }
                }
            }
        }

        if (effectTimer_ >= 70) {
            state = CardState::Relax;
            alive = false;
        }
    }

private:
    int effectTimer_ = 0;
};

// 19. chocolate_pult (巧克力投手): every 3rd lob is a 2x-damage stunning large chocolate; shape 2 lobs 2x
class ChocolatePultCard final : public CardBase {
public:
    void OnCreate(BattleWorld& world) override {
        CardBase::OnCreate(world);
        spriteName = SelectShapeSprite("spr_chocolate_pult", "spr_chocolate_pult_1", "spr_chocolate_pult_2", shape);
    }

    void OnStep(BattleWorld& world) override {
        if (world.IsPaused()) {
            return;
        }
        if (!StepCardStatusAndCheckCanAct(*this, world)) {
            return;
        }
        if (FindNearestRowTarget(world, gridRow, x - 20.0f,
                                 11.0f * kGridCellSizeX, true) == nullptr) {
            attackTimer = 0;
            shotMask_ = 0;
            state = CardState::Idle;
            return;
        }
        const int effFlash = isSlowdown ? 10 : 5;
        const int windup = 7 * effFlash;
        const int curCycle = std::max(windup + 1, cycle > 0 ? cycle : 150);
        if (attackTimer < curCycle - windup) {
            ++attackTimer;
            shotMask_ = 0;
            state = CardState::Idle;
        } else if (attackTimer < curCycle) {
            if (state != CardState::Attack) {
                state = CardState::Attack;
                const bool nextLarge = ((largeCount_ + 1) >= 3);
                SpriteAnimSystem::NotifyCardAttack(id, nextLarge ? 1 : 0);
            }
            ++attackTimer;
            if ((shotMask_ & 1) == 0 && attackTimer >= curCycle - 10) {
                shotMask_ |= 1;
                ThrowChocolate(world);
            }
        } else {
            if ((shotMask_ & 1) == 0) {
                ThrowChocolate(world);
            }
            if (shape >= 2) {
                ThrowChocolate(world);
            }
            attackTimer = 0;
            shotMask_ = 0;
            state = CardState::Idle;
        }
    }

    void OnAttack(BattleWorld& world) override {
        if (FindNearestRowTarget(world, gridRow, x - 20.0f, 11.0f * kGridCellSizeX, true) == nullptr) {
            return;
        }
        ThrowChocolate(world);
        if (shape >= 2) {
            ThrowChocolate(world);
        }
    }

private:
    void ThrowChocolate(BattleWorld& world) {
        ++largeCount_;
        const bool isLarge = (largeCount_ >= 3);
        if (isLarge) {
            largeCount_ = 0;
        }
        const float baseDmg = (atk > 0.0f) ? atk : 20.0f;
        const float dmg = isLarge ? (baseDmg * 2.0f) : baseDmg;
        const char* bid = isLarge
            ? ((shape >= 1) ? "p4a_bullet_choco_large_s1" : "p4a_bullet_choco_large_s0")
            : ((shape >= 1) ? "p4a_bullet_choco_s1" : "p4a_bullet_choco_s0");
        // Upstream obj_chocolate_pult/Other_11.gml: (x - 20, drawY - 125); drawY = y + 22 -> y - 103.
        world.SpawnBullet(bid, x - 20.0f, y - 103.0f, gridRow, dmg, DamageType::Lobbed);
        BattleEventBus::Instance().EmitSfx("snd_throw", 0.65f);
    }

    int largeCount_ = 0;
    int shotMask_ = 0;
};

// 20. chocolate_cannon (巧克力大炮): heavy 3x3 artillery bombardier (2 shells per cycle on shape 2)
class ChocolateCannonCard final : public CardBase {
public:
    void OnCreate(BattleWorld& world) override {
        CardBase::OnCreate(world);
        spriteName = SelectShapeSprite("spr_chocolate_cannon", "spr_chocolate_cannon_1",
                                       "spr_chocolate_cannon_2", shape);
        if (originCycle <= 0) {
            originCycle = 2100;
            cycle = 2100;
        }
        // Upstream obj_chocolate_cannon/Create_0.gml: attack_timer = cycle - 60
        attackTimer = std::max(0, originCycle - 60);
        firedFirst_ = false;
    }

    void OnStep(BattleWorld& world) override {
        if (world.IsPaused()) {
            return;
        }
        if (!StepCardStatusAndCheckCanAct(*this, world)) {
            return;
        }
        const int effFlash = isSlowdown ? 10 : 5;
        const int windup = 10 * effFlash;
        const int curCycle = std::max(windup + 1, cycle > 0 ? cycle : 2100);
        if (attackTimer < curCycle - windup) {
            ++attackTimer;
            firedFirst_ = false;
            state = CardState::Idle;
        } else if (attackTimer < curCycle) {
            ++attackTimer;
            state = CardState::Attack;
            if (!firedFirst_ && attackTimer >= curCycle - 5) {
                firedFirst_ = true;
                LaunchShell(world);
            }
        } else {
            if (!firedFirst_) {
                LaunchShell(world);
            }
            if (shape >= 2) {
                LaunchShell(world);
            }
            attackTimer = 0;
            firedFirst_ = false;
            state = CardState::Idle;
        }
    }

    void OnAttack(BattleWorld& world) override {
        LaunchShell(world);
        if (shape >= 2) {
            LaunchShell(world);
        }
    }

private:
    void LaunchShell(BattleWorld& world) {
        const float dmg = (atk > 0.0f) ? atk : ((shape == 1) ? 1170.0f : 900.0f);
        // Upstream obj_chocolate_cannon/Other_11.gml: (x, drawY - 60); drawY = y + 22 -> y - 38.
        world.SpawnBullet("p4a_bullet_chococannon", x, y - 38.0f, gridRow, dmg, DamageType::Ash);
        BattleEventBus::Instance().EmitSfx("snd_lobster_cannon", 0.85f);
        flashValue = 110.0f;
    }

    bool firedFirst_ = false;
};

// 21. firework_dragon (花火龙): instant burst producer yielding 6 flames (shape 0/1) or 12 flames (shape 2)
class FireworkDragonCard final : public CardBase {
public:
    void OnCreate(BattleWorld& world) override {
        CardBase::OnCreate(world);
        spriteName = SelectShapeSprite("spr_firework_dragon", "spr_firework_dragon_1",
                                       "spr_firework_dragon_2", shape);
        invincible = true;
    }

    void OnStep(BattleWorld& world) override {
        if (world.IsPaused()) {
            return;
        }
        iceTimer = 0;
        isSlowdown = false;
        frozenTimer = 0;
        isFrozen = false;
        if (flashValue > 0.0f) {
            flashValue = std::max(0.0f, flashValue - 10.0f);
        }

        ++celebrationTick_;
        if (celebrationTick_ > 60) {
            state = CardState::Attack;
        }
        // Upstream obj_firework_dragon/Step_0.gml: first_produce_delay=60, flash_speed=6 -> bursts at 96, 120, 144, destroy at 197.
        if (celebrationTick_ == 96 || celebrationTick_ == 120 || celebrationTick_ == 144) {
            const int fp = (flameProduce > 0) ? flameProduce : 25;
            const int perBurst = (shape >= 2) ? 4 : 2;
            for (int i = 0; i < perBurst; ++i) {
                const float ox = static_cast<float>(world.NextRandomInt(-32, 32));
                const float oy = static_cast<float>(world.NextRandomInt(-6, 14));
                world.SpawnFlame(x + ox, y - 48.0f, y + oy, fp);
            }
            flashValue = 140.0f;
        }
        if (celebrationTick_ >= 197) {
            alive = false;
        }
    }

private:
    int celebrationTick_ = 0;
};

// 22. cherry_pudding (樱桃反弹布丁): rebounds friendly bullets with +atk damage + passive heal/thorns
class CherryPuddingCard final : public CardBase {
public:
    void OnCreate(BattleWorld& world) override {
        CardBase::OnCreate(world);
        spriteName = SelectShapeSprite("spr_cherry_pudding", "spr_cherry_pudding_1",
                                       "spr_cherry_pudding_2", shape);
    }

    void OnStep(BattleWorld& world) override {
        if (world.IsPaused()) {
            return;
        }
        CardBase::OnStep(world);
        if (!alive || isFrozen || isMedusaStatue) {
            return;
        }

        // Rebound overlapping straight bullets (including Phase 3 DeliciousCards bullets!)
        const float bonus = (atk > 0.0f) ? atk : ((shape >= 2) ? 4.0f : 3.0f);
        for (const auto& up : world.GetBullets()) {
            BulletBase* b = up.get();
            if (!b || !b->alive || b->bounced) {
                continue;
            }
            const bool canBounce =
                b->collidesBounce ||
                b->bulletId == "xiaolongbao" ||
                b->bulletId == "icelongbao" ||
                b->bulletId == "coffeecup";
            if (!canBounce) {
                continue;
            }
            if (std::fabs(b->vy) < 0.01f) {
                if (b->row == gridRow && std::fabs(b->x - x) <= 44.0f) {
                    b->vx = -b->vx;
                    b->damage += bonus;
                    b->bounced = true;
                    flashValue = 110.0f;
                }
            } else {
                if (std::fabs(b->x - x) <= 44.0f && std::fabs(b->y - y) <= 44.0f) {
                    b->vy = -b->vy;
                    b->damage += bonus;
                    b->bounced = true;
                    flashValue = 110.0f;
                }
            }
        }

        // Upstream obj_cherry_pudding/Step_0.gml:10-43: self-regeneration & thorns require
        // the "pineapple_pudding" cookbook (signaled via range >= 250.0f across shapes 0/1/2).
        if (!HasPineapplePuddingCookbook(world) || frozenTimer > 0) {
            return;
        }

        ++healTick_;
        const int healInterval = isSlowdown ? 120 : 60;
        if (healTick_ >= healInterval) {
            healTick_ = 0;
            if (hp < maxHp) {
                hp = std::min(maxHp, hp + 10.0f);
                BattleEventBus::Instance().EmitVfx("spr_card_heal_effect", x, y + 30.0f, 1.4f, 50);
            }
        }
    }

    void OnDamaged(BattleWorld& world, float damage) override {
        const float beforeHp = hp;
        CardBase::OnDamaged(world, damage);
        if (isFrozen || frozenTimer > 0 || !HasPineapplePuddingCookbook(world)) {
            return;
        }
        const float lost = std::max(0.0f, beforeHp - hp);
        if (lost > 0.0f) {
            for (EnemyBase* e : world.FindEnemiesInRadius(x, y, 250.0f)) {
                if (e && e->alive && e->hp > 0.0f && std::abs(e->gridRow - gridRow) <= 1) {
                    e->OnTakeDamage(world, lost, DamageType::TrueDamage);
                }
            }
        }
    }

private:
    bool HasPineapplePuddingCookbook(const BattleWorld& world) const {
        if (range >= 250.0f) {
            return true;
        }
        if (const CardDef* def = world.FindCardDef(cardId)) {
            const int s = std::clamp(star, 0, kMaxCardStars - 1);
            return def->GetShape(shape).range[s] >= 250.0f;
        }
        return false;
    }

    int healTick_ = 0;
};

// 23. double_ice_long_bao (双层冰冻小笼包): freeze-immune 2-round ice shooter
class DoubleIceLongBaoCard final : public CardBase {
public:
    void OnCreate(BattleWorld& world) override {
        CardBase::OnCreate(world);
        spriteName = "spr_double_ice_long_bao";
    }

    void OnStep(BattleWorld& world) override {
        iceTimer = 0;
        isSlowdown = false;
        frozenTimer = 0;
        isFrozen = false;
        if (world.IsPaused()) {
            return;
        }
        if (!StepCardStatusAndCheckCanAct(*this, world)) {
            return;
        }
        iceTimer = 0;
        isSlowdown = false;
        frozenTimer = 0;
        isFrozen = false;
        cycle = originCycle;
        if (FindNearestRowTarget(world, gridRow, x - 20.0f,
                                 10.5f * kGridCellSizeX, false) == nullptr) {
            attackTimer = 0;
            firedFirst_ = false;
            state = CardState::Idle;
            return;
        }
        const int windup = 11 * 5;
        const int curCycle = std::max(windup + 1, cycle > 0 ? cycle : 90);
        if (attackTimer < curCycle - windup) {
            ++attackTimer;
            firedFirst_ = false;
            state = CardState::Idle;
        } else if (attackTimer < curCycle) {
            ++attackTimer;
            state = CardState::Attack;
            if (!firedFirst_ && attackTimer >= curCycle - 20) {
                firedFirst_ = true;
                FireIce(world);
            }
        } else {
            if (!firedFirst_) {
                FireIce(world);
            }
            FireIce(world);
            attackTimer = 0;
            firedFirst_ = false;
            state = CardState::Idle;
        }
    }

    void OnAttack(BattleWorld& world) override {
        if (FindNearestRowTarget(world, gridRow, x - 20.0f, 10.5f * kGridCellSizeX, false) == nullptr) {
            return;
        }
        FireIce(world);
        FireIce(world);
    }

private:
    void FireIce(BattleWorld& world) {
        const float dmg = (atk > 0.0f) ? atk : 10.0f;
        // Upstream obj_double_ice_long_bao/Other_11.gml: (x + 40, drawY - 75); drawY = y + 22 -> y - 53.
        world.SpawnBullet("p4a_bullet_icelongbao", x + 40.0f, y - 53.0f, gridRow, dmg, DamageType::Ice);
        BattleEventBus::Instance().EmitSfx("snd_shot", 0.6f);
    }

    bool firedFirst_ = false;
};

// 24. cat_chest (猫猫箱): scares mice to adjacent lane + strips shields + deals true damage
class CatChestCard final : public CardBase {
public:
    void OnCreate(BattleWorld& world) override {
        CardBase::OnCreate(world);
        UpdateDamageSprite();
        prevHp_ = hp;
    }

    void OnDamaged(BattleWorld& world, float damage) override {
        CardBase::OnDamaged(world, damage);
        UpdateDamageSprite();
    }

    void OnStep(BattleWorld& world) override {
        if (world.IsPaused()) {
            return;
        }
        UpdateDamageSprite();
        if (!StepCardStatusAndCheckCanAct(*this, world)) {
            return;
        }

        bool hasNearbyEnemy = false;
        for (const auto& up : world.GetEnemies()) {
            const EnemyBase* e = up.get();
            if (e && e->alive && e->hp > 0.0f && e->gridRow == gridRow &&
                CanHitNormal(world, *e) &&
                e->x >= x - 35.0f && e->x <= x + kGridCellSizeX * 1.6f) {
                hasNearbyEnemy = true;
                break;
            }
        }

        if (hp < prevHp_ && hasNearbyEnemy && state != CardState::Attack) {
            state = CardState::Attack;
            atkTick_ = 0;
        }
        prevHp_ = hp;

        if (state == CardState::Attack) {
            if (atkTick_ == 20 && hasNearbyEnemy) {
                const float dmg = (atk > 0.0f) ? atk : 10.0f;
                bool triggeredAny = false;
                for (const auto& up : world.GetEnemies()) {
                    EnemyBase* e = up.get();
                    if (e && e->alive && e->hp > 0.0f && e->gridRow == gridRow &&
                        CanHitNormal(world, *e) &&
                        e->x >= x - 35.0f && e->x <= x + kGridCellSizeX * 1.6f) {
                        // Upstream obj_cat_chest/Other_11.gml: strip front shield & can_mouse can, deal TrueDamage, scare!
                        e->shieldHp = 0.0f;
                        if (IsCanMouseFamily(*e) && e->state != EnemyState::Acting &&
                            e->state != EnemyState::Dead &&
                            e->spriteName.find("_with_can") != std::string::npos) {
                            e->OnTakeDamage(world, 0.0f, DamageType::Ash);
                        }
                        e->OnTakeDamage(world, dmg, DamageType::TrueDamage);
                        if (e->alive && e->hp > 0.0f) {
                            ScareEnemyToAdjacentRow(world, *e, gridCol);
                        }
                        triggeredAny = true;
                    }
                }
                if (triggeredAny) {
                    BattleEventBus::Instance().EmitSfx("snd_hit3", 0.75f);
                }
            }
            ++atkTick_;
            const int effFlash = isSlowdown ? 10 : 5;
            if (atkTick_ >= 26 * effFlash) {
                atkTick_ = 0;
                state = CardState::Idle;
            }
        }
    }

private:
    void UpdateDamageSprite() {
        if (hp <= 0.33f * maxHp) {
            spriteName = "spr_cat_chest_3";
        } else if (hp <= 0.67f * maxHp) {
            spriteName = "spr_cat_chest_2";
        } else {
            spriteName = "spr_cat_chest_1";
        }
    }

    float prevHp_ = 50.0f;
    int atkTick_ = 0;
};

// 25. skewer_bomb (麻辣串炸弹): anti-air proximity mine destroying airborne mice in cell
class SkewerBombCard final : public CardBase {
public:
    void OnCreate(BattleWorld& world) override {
        CardBase::OnCreate(world);
        spriteName = "spr_skewer_bomb";
    }

    void OnStep(BattleWorld& world) override {
        if (world.IsPaused()) {
            return;
        }
        CardBase::OnStep(world);
        if (!alive || isFrozen || isMedusaStatue) {
            return;
        }

        bool airInTrigger = false;
        for (const auto& up : world.GetEnemies()) {
            const EnemyBase* e = up.get();
            if (e && e->alive && e->hp > 0.0f && e->gridRow == gridRow &&
                e->feature == TargetFeature::Air && !IsStealthedGhost(world, *e) &&
                std::fabs(e->x - x) <= kGridCellSizeX) {
                airInTrigger = true;
                break;
            }
        }

        if (airInTrigger) {
            const float dmg = (atk > 0.0f) ? atk : 900.0f;
            const float blastHalfWidth = 1.5f * kGridCellSizeX;
            for (const auto& up : world.GetEnemies()) {
                EnemyBase* victim = up.get();
                if (!victim || !victim->alive || victim->hp <= 0.0f ||
                    victim->gridRow != gridRow ||
                    victim->feature != TargetFeature::Air ||
                    IsStealthedGhost(world, *victim)) {
                    continue;
                }
                if (BombInBlast(*victim, x, gridRow, blastHalfWidth, 0)) {
                    BombHitEnemy(world, *victim, dmg);
                }
            }
            BattleEventBus::Instance().EmitSfx("snd_mouse_clip_explode", 0.9f);
            BattleEventBus::Instance().EmitVfx("spr_skewer_bomb_effect", x, y - 24.0f, 1.8f, 30);
            alive = false;
        }
    }
};

// 26. gatlin_ice_long_bao (机枪冰冻小笼包): freeze-immune rapid 4-shot (6-shot shape 2) ice shooter
class GatlinIceLongBaoCard final : public CardBase {
public:
    void OnCreate(BattleWorld& world) override {
        CardBase::OnCreate(world);
        spriteName = "spr_gatlin_ice_long_bao";
    }

    void OnStep(BattleWorld& world) override {
        iceTimer = 0;
        isSlowdown = false;
        frozenTimer = 0;
        isFrozen = false;
        if (world.IsPaused()) {
            return;
        }
        if (!StepCardStatusAndCheckCanAct(*this, world)) {
            return;
        }
        iceTimer = 0;
        isSlowdown = false;
        frozenTimer = 0;
        isFrozen = false;
        cycle = originCycle;
        if (FindNearestRowTarget(world, gridRow, x - 20.0f,
                                 11.0f * kGridCellSizeX, false) == nullptr) {
            attackTimer = 0;
            shotMask_ = 0;
            state = CardState::Idle;
            return;
        }
        const int windup = 12 * 5;
        const int curCycle = std::max(windup + 1, cycle > 0 ? cycle : 90);
        if (attackTimer < curCycle - windup) {
            ++attackTimer;
            shotMask_ = 0;
            state = CardState::Idle;
        } else if (attackTimer < curCycle) {
            ++attackTimer;
            state = CardState::Attack;
            if (shape >= 2) {
                static const int kLeads6[5] = {30, 24, 18, 12, 6};
                for (int i = 0; i < 5; ++i) {
                    if ((shotMask_ & (1 << i)) == 0 && attackTimer >= curCycle - kLeads6[i]) {
                        shotMask_ |= (1 << i);
                        FireOne(world);
                    }
                }
            } else {
                static const int kLeads4[3] = {30, 20, 10};
                for (int i = 0; i < 3; ++i) {
                    if ((shotMask_ & (1 << i)) == 0 && attackTimer >= curCycle - kLeads4[i]) {
                        shotMask_ |= (1 << i);
                        FireOne(world);
                    }
                }
            }
        } else {
            const int preCount = (shape >= 2) ? 5 : 3;
            for (int i = 0; i < preCount; ++i) {
                if ((shotMask_ & (1 << i)) == 0) {
                    FireOne(world);
                }
            }
            FireOne(world);
            attackTimer = 0;
            shotMask_ = 0;
            state = CardState::Idle;
        }
    }

    void OnAttack(BattleWorld& world) override {
        if (FindNearestRowTarget(world, gridRow, x - 20.0f, 11.0f * kGridCellSizeX, false) == nullptr) {
            return;
        }
        const int totalShots = (shape >= 2) ? 6 : 4;
        for (int i = 0; i < totalShots; ++i) {
            FireOne(world);
        }
    }

private:
    void FireOne(BattleWorld& world) {
        const float dmg = (atk > 0.0f) ? atk : 15.0f;
        // Upstream obj_gatlin_ice_long_bao/Other_11.gml: (x + 40, drawY - 75); drawY = y + 22 -> y - 53.
        world.SpawnBullet("p4a_bullet_icelongbao", x + 40.0f, y - 53.0f, gridRow, dmg, DamageType::Ice);
        BattleEventBus::Instance().EmitSfx("snd_shot", 0.6f);
    }

    int shotMask_ = 0;
};

// 27. aquarius_elve (水瓶座精灵): 5-row x 5-col cross instant explosion
class AquariusElveCard final : public CardBase {
public:
    void OnCreate(BattleWorld& world) override {
        CardBase::OnCreate(world);
        spriteName = SelectShapeSprite("spr_aquarius_elve", "spr_aquarius_elve_1", "spr_aquarius_elve_2", shape);
        invincible = true;
        fuse_ = 35;
    }

    void OnStep(BattleWorld& world) override {
        if (world.IsPaused()) {
            return;
        }
        CardBase::OnStep(world);
        if (!alive) {
            return;
        }
        if (isSlowdown && (world.GetBattleTick() % 2u == 1u)) {
            return;
        }
        --fuse_;
        if (fuse_ <= 0) {
            float dmg = (atk > 0.0f) ? atk : 900.0f;
            if (shape >= 1) {
                dmg *= 1.3f;
            }
            const float rowHalfWidth = 3.0f * kGridCellSizeX;
            const int vertRowRadius = (shape >= 3) ? world.GetRows() : 2;
            for (const auto& up : world.GetEnemies()) {
                EnemyBase* e = up.get();
                if (!e || !e->alive || e->hp <= 0.0f) {
                    continue;
                }
                const bool hitHoriz = BombInBlast(*e, x, gridRow, rowHalfWidth, 0);
                const bool hitVert = BombInBlast(*e, x, gridRow, 100.0f, vertRowRadius);
                if (hitHoriz) {
                    if (!BombHitEnemy(world, *e, dmg)) {
                        continue;
                    }
                }
                if (hitVert) {
                    BombHitEnemy(world, *e, dmg);
                }
            }
            BattleEventBus::Instance().EmitSfx("snd_bottle_explode", 0.95f);
            BattleEventBus::Instance().EmitVfx("spr_wine_bottle_bomb_explode", x, y, 2.0f, 35);
            for (int dc = -2; dc <= 2; ++dc) {
                if (dc != 0 && world.IsInsideGrid(gridCol + dc, gridRow)) {
                    const WorldPos p = world.GridToWorld(gridCol + dc, gridRow);
                    BattleEventBus::Instance().EmitVfx("spr_wine_bottle_bomb_explode", p.x, p.y, 1.5f, 35);
                }
            }
            for (int dr = -2; dr <= 2; ++dr) {
                if (dr != 0 && world.IsInsideGrid(gridCol, gridRow + dr)) {
                    const WorldPos p = world.GridToWorld(gridCol, gridRow + dr);
                    BattleEventBus::Instance().EmitVfx("spr_wine_bottle_bomb_explode", p.x, p.y, 1.5f, 35);
                }
            }
            alive = false;
        }
    }

private:
    int fuse_ = 35;
};

// 28. tar_sprayer (焦油喷壶): 4-cell (shape 0) or 6-cell (shape 1/2) piercing tar spray, ignitable by brazier
class TarSprayerCard final : public CardBase {
public:
    void OnCreate(BattleWorld& world) override {
        CardBase::OnCreate(world);
        spriteName = SelectShapeSprite("spr_tar_sprayer", "spr_tar_sprayer_1", "spr_tar_sprayer_2", shape);
    }

    void OnStep(BattleWorld& world) override {
        if (world.IsPaused()) {
            return;
        }
        if (!StepCardStatusAndCheckCanAct(*this, world)) {
            return;
        }
        const int reachCols = (shape >= 1) ? 7 : 5;
        if (FindNearestRowTarget(world, gridRow, x - 20.0f,
                                 static_cast<float>(reachCols) * kGridCellSizeX, false) == nullptr) {
            attackTimer = 0;
            sprayed_ = false;
            state = CardState::Idle;
            return;
        }
        const int effFlash = isSlowdown ? 10 : 5;
        const int windup = 9 * effFlash;
        const int curCycle = std::max(windup + 1, cycle > 0 ? cycle : 120);
        if (attackTimer < curCycle - windup) {
            ++attackTimer;
            sprayed_ = false;
            state = CardState::Idle;
        } else if (attackTimer < curCycle) {
            ++attackTimer;
            state = CardState::Attack;
            if (!sprayed_ && attackTimer >= curCycle - 6 * effFlash) {
                sprayed_ = true;
                SprayTar(world);
            }
        } else {
            if (!sprayed_) {
                SprayTar(world);
            }
            attackTimer = 0;
            sprayed_ = false;
            state = CardState::Idle;
        }
    }

    void OnAttack(BattleWorld& world) override {
        const int reachCols = (shape >= 1) ? 7 : 5;
        if (FindNearestRowTarget(world, gridRow, x - 20.0f,
                                 static_cast<float>(reachCols) * kGridCellSizeX, false) == nullptr) {
            return;
        }
        SprayTar(world);
    }

private:
    void SprayTar(BattleWorld& world) {
        const float dmg = (atk > 0.0f) ? atk : ((shape >= 2) ? 30.0f : 20.0f);
        const char* bid = (shape >= 2) ? "p4a_bullet_tar_s2"
                        : (shape == 1) ? "p4a_bullet_tar_s1"
                                       : "p4a_bullet_tar_s0";
        // Upstream obj_tar_sprayer/Other_11.gml: (x + 50, drawY - 75); drawY = y + 22 -> y - 53.
        world.SpawnBullet(bid, x + 50.0f, y - 53.0f, gridRow, dmg, DamageType::Pierce);
        BattleEventBus::Instance().EmitSfx("snd_coffee_pot_attack", 0.65f);
    }

    bool sprayed_ = false;
};

// 29. hotdog_cannon (热狗大炮): chilling anti-air/ground cannon with shape-scaled anti-air bursts
class HotdogCannonCard final : public CardBase {
public:
    void OnCreate(BattleWorld& world) override {
        CardBase::OnCreate(world);
        spriteName = SelectShapeSprite("spr_hotdog_cannon", "spr_hotdog_cannon_1", "spr_hotdog_cannon_2", shape);
    }

    void OnStep(BattleWorld& world) override {
        if (world.IsPaused()) {
            return;
        }
        if (!StepCardStatusAndCheckCanAct(*this, world)) {
            return;
        }
        bool hasAir = false;
        bool hasGround = false;
        QueryLaneTargets(world, hasAir, hasGround);
        if (!hasAir && !hasGround) {
            attackTimer = 0;
            shotMask_ = 0;
            state = CardState::Idle;
            return;
        }
        const int effFlash = isSlowdown ? 10 : 5;
        const int windup = 7 * effFlash;
        const int curCycle = std::max(windup + 1, cycle > 0 ? cycle : 90);
        if (attackTimer < curCycle - windup) {
            ++attackTimer;
            shotMask_ = 0;
            state = CardState::Idle;
        } else if (attackTimer < curCycle) {
            ++attackTimer;
            state = CardState::Attack;
            if ((shotMask_ & 1) == 0 && attackTimer >= curCycle - 15) {
                shotMask_ |= 1;
                if (hasAir && shape >= 2) {
                    FireHotdog(world, true);
                }
            }
            if ((shotMask_ & 2) == 0 && attackTimer >= curCycle - 10) {
                shotMask_ |= 2;
                if (hasAir && shape >= 1) {
                    FireHotdog(world, true);
                }
            }
            if ((shotMask_ & 4) == 0 && attackTimer >= curCycle - 5) {
                shotMask_ |= 4;
                if (hasAir || shape >= 2) {
                    FireHotdog(world, hasAir);
                }
            }
        } else {
            if ((shotMask_ & 1) == 0 && hasAir && shape >= 2) {
                FireHotdog(world, true);
            }
            if ((shotMask_ & 2) == 0 && hasAir && shape >= 1) {
                FireHotdog(world, true);
            }
            if ((shotMask_ & 4) == 0 && (hasAir || shape >= 2)) {
                FireHotdog(world, hasAir);
            }
            FireHotdog(world, hasAir);
            attackTimer = 0;
            shotMask_ = 0;
            state = CardState::Idle;
        }
    }

    void OnAttack(BattleWorld& world) override {
        bool hasAir = false;
        bool hasGround = false;
        QueryLaneTargets(world, hasAir, hasGround);
        if (!hasAir && !hasGround) {
            return;
        }
        int totalShots = 1;
        if (hasAir) {
            totalShots = (shape >= 2) ? 4 : ((shape == 1) ? 3 : 2);
        } else if (shape >= 2) {
            totalShots = 2;
        }
        for (int i = 0; i < totalShots; ++i) {
            FireHotdog(world, hasAir);
        }
    }

private:
    void QueryLaneTargets(BattleWorld& world, bool& hasAir, bool& hasGround) const {
        hasAir = false;
        hasGround = false;
        for (const auto& up : world.GetEnemies()) {
            const EnemyBase* e = up.get();
            if (!e || !e->alive || e->hp <= 0.0f || e->gridRow != gridRow) {
                continue;
            }
            if (e->x >= x - 20.0f && e->x <= x + 11.0f * kGridCellSizeX) {
                if (e->feature == TargetFeature::Air) {
                    if (!IsStealthedGhost(world, *e)) {
                        hasAir = true;
                        break;
                    }
                } else if (CanHitNormal(world, *e)) {
                    hasGround = true;
                }
            }
        }
    }

    void FireHotdog(BattleWorld& world, bool airMode) {
        const float dmg = (atk > 0.0f) ? atk : 50.0f;
        const char* bid = airMode ? "p4a_bullet_hotdog_air" : "p4a_bullet_hotdog_ground";
        // Upstream obj_hotdog_cannon/Other_11.gml: (x + 40, drawY - 65); drawY = y + 22 -> y - 43.
        world.SpawnBullet(bid, x + 40.0f, y - 43.0f, gridRow, dmg, DamageType::Ice);
        BattleEventBus::Instance().EmitSfx("snd_shot", 0.65f);
    }

    int shotMask_ = 0;
};

// 30 & 31. triple_long_bao & triple_ice_long_bao: right + up + down 3-direction shooters
class TripleDirectionLongBaoBase : public CardBase {
public:
    TripleDirectionLongBaoBase(const char* spr, const char* rightBid, const char* upBid,
                               const char* downBid, DamageType dmgType, bool isIce)
        : spr_(spr), rightBid_(rightBid), upBid_(upBid), downBid_(downBid),
          dmgType_(dmgType), isIce_(isIce) {}

    void OnCreate(BattleWorld& world) override {
        CardBase::OnCreate(world);
        spriteName = spr_;
    }

    void OnStep(BattleWorld& world) override {
        if (isIce_) {
            iceTimer = 0;
            isSlowdown = false;
            frozenTimer = 0;
            isFrozen = false;
        }
        if (world.IsPaused()) {
            return;
        }
        if (!StepCardStatusAndCheckCanAct(*this, world)) {
            return;
        }
        if (isIce_) {
            iceTimer = 0;
            isSlowdown = false;
            frozenTimer = 0;
            isFrozen = false;
            cycle = originCycle;
        }
        if (!HasCrossTarget(world)) {
            attackTimer = 0;
            fired_ = false;
            state = CardState::Idle;
            return;
        }
        const int effFlash = (!isIce_ && isSlowdown) ? 10 : 5;
        const int windup = 9 * effFlash;
        const int curCycle = std::max(windup + 1, cycle > 0 ? cycle : 90);
        if (attackTimer < curCycle - windup) {
            ++attackTimer;
            fired_ = false;
            state = CardState::Idle;
        } else if (attackTimer < curCycle) {
            ++attackTimer;
            state = CardState::Attack;
            if (!fired_ && attackTimer >= curCycle - 15) {
                fired_ = true;
                FireThreeWay(world);
            }
        } else {
            if (!fired_) {
                FireThreeWay(world);
            }
            attackTimer = 0;
            fired_ = false;
            state = CardState::Idle;
        }
    }

    void OnAttack(BattleWorld& world) override {
        if (!HasCrossTarget(world)) {
            return;
        }
        FireThreeWay(world);
    }

private:
    bool HasCrossTarget(BattleWorld& world) const {
        for (const auto& up : world.GetEnemies()) {
            const EnemyBase* e = up.get();
            if (!e || !e->alive || e->hp <= 0.0f || !CanHitNormal(world, *e)) {
                continue;
            }
            const bool inRowAhead = (e->gridRow == gridRow && e->x >= x - 20.0f);
            const bool inColumn = (std::fabs(e->x - x) <= 100.0f);
            if (inRowAhead || inColumn) {
                return true;
            }
        }
        return false;
    }

    void FireThreeWay(BattleWorld& world) {
        const float dmg = (atk > 0.0f) ? atk : 10.0f;
        // Upstream obj_triple_long_bao/Other_11.gml: right (x + 40, drawY - 75), vert (x, drawY - 95).
        world.SpawnBullet(rightBid_, x + 40.0f, y - 53.0f, gridRow, dmg, dmgType_);
        world.SpawnBullet(upBid_, x, y - 73.0f, gridRow, dmg, dmgType_);
        world.SpawnBullet(downBid_, x, y - 73.0f, gridRow, dmg, dmgType_);
        BattleEventBus::Instance().EmitSfx("snd_shot", 0.6f);
    }

    const char* spr_;
    const char* rightBid_;
    const char* upBid_;
    const char* downBid_;
    DamageType dmgType_;
    bool isIce_ = false;
    bool fired_ = false;
};

class TripleLongBaoCard final : public TripleDirectionLongBaoBase {
public:
    TripleLongBaoCard()
        : TripleDirectionLongBaoBase("spr_triple_long_bao", "p4a_bullet_xiaolongbao",
                                     "p4a_bullet_xlb_up", "p4a_bullet_xlb_down",
                                     DamageType::Normal, false) {}
};

class TripleIceLongBaoCard final : public TripleDirectionLongBaoBase {
public:
    TripleIceLongBaoCard()
        : TripleDirectionLongBaoBase("spr_triple_ice_long_bao", "p4a_bullet_icelongbao",
                                     "p4a_bullet_ice_up", "p4a_bullet_ice_down",
                                     DamageType::Ice, true) {}
};

// 32. whisky_bomb (威士忌炸弹): 1-column explosion (3-column explosion on shape 2)
class WhiskyBombCard final : public CardBase {
public:
    void OnCreate(BattleWorld& world) override {
        CardBase::OnCreate(world);
        spriteName = SelectShapeSprite("spr_whisky_bomb", "spr_whisky_bomb_1", "spr_whisky_bomb_2", shape);
        invincible = true;
        fuse_ = 35;
    }

    void OnStep(BattleWorld& world) override {
        if (world.IsPaused()) {
            return;
        }
        CardBase::OnStep(world);
        if (!alive) {
            return;
        }
        if (isSlowdown && (world.GetBattleTick() % 2u == 1u)) {
            return;
        }
        --fuse_;
        if (fuse_ <= 0) {
            float dmg = (atk > 0.0f) ? atk : 900.0f;
            if (shape >= 1) {
                dmg *= 1.3f;
            }
            const float halfWidth = (shape >= 2) ? 200.0f : 100.0f;
            for (const auto& up : world.GetEnemies()) {
                EnemyBase* e = up.get();
                if (!e || !e->alive || e->hp <= 0.0f) {
                    continue;
                }
                if (BombInBlast(*e, x, gridRow, halfWidth, world.GetRows())) {
                    BombHitEnemy(world, *e, dmg);
                }
            }
            ClearLaddersInRowOrCol(world, -1, gridCol, (shape >= 2) ? 1 : 0);
            BattleEventBus::Instance().EmitSfx("snd_bottle_explode", 0.95f);

            const int colSpan = (shape >= 2) ? 1 : 0;
            for (int dc = -colSpan; dc <= colSpan; ++dc) {
                const int c = gridCol + dc;
                if (c < 0 || c >= world.GetCols()) {
                    continue;
                }
                for (int r = 0; r < world.GetRows(); ++r) {
                    const WorldPos p = world.GridToWorld(c, r);
                    BattleEventBus::Instance().EmitVfx("spr_wine_bottle_bomb_explode", p.x, p.y, 1.8f, 35);
                }
            }
            alive = false;
        }
    }

private:
    int fuse_ = 35;
};

} // namespace

// ==================== Static Factory Registrations ====================

// Custom projectiles (strictly prefixed with p4a_bullet_ to prevent collisions)
FVM_REGISTER_BULLET("p4a_bullet_xiaolongbao", P4aXiaolongbaoBullet);
FVM_REGISTER_BULLET("p4a_bullet_icelongbao", P4aIcelongbaoBullet);
FVM_REGISTER_BULLET("p4a_bullet_waterpipe_right", P4aWaterpipeRightBullet);
FVM_REGISTER_BULLET("p4a_bullet_waterpipe_left", P4aWaterpipeLeftBullet);
FVM_REGISTER_BULLET("p4a_bullet_xlb_up", P4aXlbUpBullet);
FVM_REGISTER_BULLET("p4a_bullet_xlb_down", P4aXlbDownBullet);
FVM_REGISTER_BULLET("p4a_bullet_ice_up", P4aIceUpBullet);
FVM_REGISTER_BULLET("p4a_bullet_ice_down", P4aIceDownBullet);
FVM_REGISTER_BULLET("p4a_bullet_takoyaki", P4aTakoyakiBullet);
FVM_REGISTER_BULLET("p4a_bullet_takoyaki_delayed", P4aTakoyakiDelayedBullet);
FVM_REGISTER_BULLET("p4a_bullet_egg_s0", P4aEggBulletS0);
FVM_REGISTER_BULLET("p4a_bullet_egg_s2", P4aEggBulletS2);
FVM_REGISTER_BULLET("p4a_bullet_ice_egg_s0", P4aIceEggBulletS0);
FVM_REGISTER_BULLET("p4a_bullet_ice_egg_s2", P4aIceEggBulletS2);
FVM_REGISTER_BULLET("p4a_bullet_sausage_ground", P4aSausageGroundBullet);
FVM_REGISTER_BULLET("p4a_bullet_sausage_air", P4aSausageAirBullet);
FVM_REGISTER_BULLET("p4a_bullet_choco_s0", P4aChocoNormalS0);
FVM_REGISTER_BULLET("p4a_bullet_choco_s1", P4aChocoNormalS1);
FVM_REGISTER_BULLET("p4a_bullet_choco_large_s0", P4aChocoLargeS0);
FVM_REGISTER_BULLET("p4a_bullet_choco_large_s1", P4aChocoLargeS1);
FVM_REGISTER_BULLET("p4a_bullet_chococannon", P4aChocolateCannonBullet);
FVM_REGISTER_BULLET("p4a_bullet_tar_s0", P4aTarBulletS0);
FVM_REGISTER_BULLET("p4a_bullet_tar_s1", P4aTarBulletS1);
FVM_REGISTER_BULLET("p4a_bullet_tar_s2", P4aTarBulletS2);
FVM_REGISTER_BULLET("p4a_bullet_hotdog_ground", P4aHotdogGroundBullet);
FVM_REGISTER_BULLET("p4a_bullet_hotdog_air", P4aHotdogAirBullet);

// All 32 Phase 4 Slice-A Cards
FVM_REGISTER_CARD("cat_box", CatBoxCard);
FVM_REGISTER_CARD("large_fire", LargeFireCard);
FVM_REGISTER_CARD("iron_fishbone", IronFishboneCard);
FVM_REGISTER_CARD("gatlin_long_bao", GatlinLongBaoCard);
FVM_REGISTER_CARD("rotating_coffee_pot", RotatingCoffeePotCard);
FVM_REGISTER_CARD("takoyaki", TakoyakiCard);
FVM_REGISTER_CARD("wine_bottle_bomb", WineBottleBombCard);
FVM_REGISTER_CARD("egg_boiler_pult", EggBoilerPultCard);
FVM_REGISTER_CARD("double_water_pipe", DoubleWaterPipeCard);
FVM_REGISTER_CARD("melon_shield", MelonShieldCard);
FVM_REGISTER_CARD("ice_egg_boiler_pult", IceEggBoilerPultCard);
FVM_REGISTER_CARD("coffee_grounds", CoffeeGroundsCard);
FVM_REGISTER_CARD("hamburger", HamburgerCard);
FVM_REGISTER_CARD("steel_wool", SteelWoolCard);
FVM_REGISTER_CARD("wooden_cork", WoodenCorkCard);
FVM_REGISTER_CARD("sausage", SausageCard);
FVM_REGISTER_CARD("oil_lamp", OilLampCard);
FVM_REGISTER_CARD("ventilation_fan", VentilationFanCard);
FVM_REGISTER_CARD("chocolate_pult", ChocolatePultCard);
FVM_REGISTER_CARD("chocolate_cannon", ChocolateCannonCard);
FVM_REGISTER_CARD("firework_dragon", FireworkDragonCard);
FVM_REGISTER_CARD("cherry_pudding", CherryPuddingCard);
FVM_REGISTER_CARD("double_ice_long_bao", DoubleIceLongBaoCard);
FVM_REGISTER_CARD("cat_chest", CatChestCard);
FVM_REGISTER_CARD("skewer_bomb", SkewerBombCard);
FVM_REGISTER_CARD("gatlin_ice_long_bao", GatlinIceLongBaoCard);
FVM_REGISTER_CARD("aquarius_elve", AquariusElveCard);
FVM_REGISTER_CARD("tar_sprayer", TarSprayerCard);
FVM_REGISTER_CARD("hotdog_cannon", HotdogCannonCard);
FVM_REGISTER_CARD("triple_long_bao", TripleLongBaoCard);
FVM_REGISTER_CARD("triple_ice_long_bao", TripleIceLongBaoCard);
FVM_REGISTER_CARD("whisky_bomb", WhiskyBombCard);

void RegisterPhase4CardsA() {
    auto& reg = BehaviorRegistry::Instance();
    reg.RegisterCard("cat_box", []() { return std::make_unique<CatBoxCard>(); });
    reg.RegisterCard("large_fire", []() { return std::make_unique<LargeFireCard>(); });
    reg.RegisterCard("iron_fishbone", []() { return std::make_unique<IronFishboneCard>(); });
    reg.RegisterCard("gatlin_long_bao", []() { return std::make_unique<GatlinLongBaoCard>(); });
    reg.RegisterCard("rotating_coffee_pot", []() { return std::make_unique<RotatingCoffeePotCard>(); });
    reg.RegisterCard("takoyaki", []() { return std::make_unique<TakoyakiCard>(); });
    reg.RegisterCard("wine_bottle_bomb", []() { return std::make_unique<WineBottleBombCard>(); });
    reg.RegisterCard("egg_boiler_pult", []() { return std::make_unique<EggBoilerPultCard>(); });
    reg.RegisterCard("double_water_pipe", []() { return std::make_unique<DoubleWaterPipeCard>(); });
    reg.RegisterCard("melon_shield", []() { return std::make_unique<MelonShieldCard>(); });
    reg.RegisterCard("ice_egg_boiler_pult", []() { return std::make_unique<IceEggBoilerPultCard>(); });
    reg.RegisterCard("coffee_grounds", []() { return std::make_unique<CoffeeGroundsCard>(); });
    reg.RegisterCard("hamburger", []() { return std::make_unique<HamburgerCard>(); });
    reg.RegisterCard("steel_wool", []() { return std::make_unique<SteelWoolCard>(); });
    reg.RegisterCard("wooden_cork", []() { return std::make_unique<WoodenCorkCard>(); });
    reg.RegisterCard("sausage", []() { return std::make_unique<SausageCard>(); });
    reg.RegisterCard("oil_lamp", []() { return std::make_unique<OilLampCard>(); });
    reg.RegisterCard("ventilation_fan", []() { return std::make_unique<VentilationFanCard>(); });
    reg.RegisterCard("chocolate_pult", []() { return std::make_unique<ChocolatePultCard>(); });
    reg.RegisterCard("chocolate_cannon", []() { return std::make_unique<ChocolateCannonCard>(); });
    reg.RegisterCard("firework_dragon", []() { return std::make_unique<FireworkDragonCard>(); });
    reg.RegisterCard("cherry_pudding", []() { return std::make_unique<CherryPuddingCard>(); });
    reg.RegisterCard("double_ice_long_bao", []() { return std::make_unique<DoubleIceLongBaoCard>(); });
    reg.RegisterCard("cat_chest", []() { return std::make_unique<CatChestCard>(); });
    reg.RegisterCard("skewer_bomb", []() { return std::make_unique<SkewerBombCard>(); });
    reg.RegisterCard("gatlin_ice_long_bao", []() { return std::make_unique<GatlinIceLongBaoCard>(); });
    reg.RegisterCard("aquarius_elve", []() { return std::make_unique<AquariusElveCard>(); });
    reg.RegisterCard("tar_sprayer", []() { return std::make_unique<TarSprayerCard>(); });
    reg.RegisterCard("hotdog_cannon", []() { return std::make_unique<HotdogCannonCard>(); });
    reg.RegisterCard("triple_long_bao", []() { return std::make_unique<TripleLongBaoCard>(); });
    reg.RegisterCard("triple_ice_long_bao", []() { return std::make_unique<TripleIceLongBaoCard>(); });
    reg.RegisterCard("whisky_bomb", []() { return std::make_unique<WhiskyBombCard>(); });
    reg.RegisterBullet("p4a_bullet_xiaolongbao", []() { return std::make_unique<P4aXiaolongbaoBullet>(); });
    reg.RegisterBullet("p4a_bullet_icelongbao", []() { return std::make_unique<P4aIcelongbaoBullet>(); });
    reg.RegisterBullet("p4a_bullet_waterpipe_right", []() { return std::make_unique<P4aWaterpipeRightBullet>(); });
    reg.RegisterBullet("p4a_bullet_waterpipe_left", []() { return std::make_unique<P4aWaterpipeLeftBullet>(); });
    reg.RegisterBullet("p4a_bullet_xlb_up", []() { return std::make_unique<P4aXlbUpBullet>(); });
    reg.RegisterBullet("p4a_bullet_xlb_down", []() { return std::make_unique<P4aXlbDownBullet>(); });
    reg.RegisterBullet("p4a_bullet_ice_up", []() { return std::make_unique<P4aIceUpBullet>(); });
    reg.RegisterBullet("p4a_bullet_ice_down", []() { return std::make_unique<P4aIceDownBullet>(); });
    reg.RegisterBullet("p4a_bullet_takoyaki", []() { return std::make_unique<P4aTakoyakiBullet>(); });
    reg.RegisterBullet("p4a_bullet_takoyaki_delayed", []() { return std::make_unique<P4aTakoyakiDelayedBullet>(); });
    reg.RegisterBullet("p4a_bullet_egg_s0", []() { return std::make_unique<P4aEggBulletS0>(); });
    reg.RegisterBullet("p4a_bullet_egg_s2", []() { return std::make_unique<P4aEggBulletS2>(); });
    reg.RegisterBullet("p4a_bullet_ice_egg_s0", []() { return std::make_unique<P4aIceEggBulletS0>(); });
    reg.RegisterBullet("p4a_bullet_ice_egg_s2", []() { return std::make_unique<P4aIceEggBulletS2>(); });
    reg.RegisterBullet("p4a_bullet_sausage_ground", []() { return std::make_unique<P4aSausageGroundBullet>(); });
    reg.RegisterBullet("p4a_bullet_sausage_air", []() { return std::make_unique<P4aSausageAirBullet>(); });
    reg.RegisterBullet("p4a_bullet_choco_s0", []() { return std::make_unique<P4aChocoNormalS0>(); });
    reg.RegisterBullet("p4a_bullet_choco_s1", []() { return std::make_unique<P4aChocoNormalS1>(); });
    reg.RegisterBullet("p4a_bullet_choco_large_s0", []() { return std::make_unique<P4aChocoLargeS0>(); });
    reg.RegisterBullet("p4a_bullet_choco_large_s1", []() { return std::make_unique<P4aChocoLargeS1>(); });
    reg.RegisterBullet("p4a_bullet_chococannon", []() { return std::make_unique<P4aChocolateCannonBullet>(); });
    reg.RegisterBullet("p4a_bullet_tar_s0", []() { return std::make_unique<P4aTarBulletS0>(); });
    reg.RegisterBullet("p4a_bullet_tar_s1", []() { return std::make_unique<P4aTarBulletS1>(); });
    reg.RegisterBullet("p4a_bullet_tar_s2", []() { return std::make_unique<P4aTarBulletS2>(); });
    reg.RegisterBullet("p4a_bullet_hotdog_ground", []() { return std::make_unique<P4aHotdogGroundBullet>(); });
    reg.RegisterBullet("p4a_bullet_hotdog_air", []() { return std::make_unique<P4aHotdogAirBullet>(); });
}

} // namespace fvm
