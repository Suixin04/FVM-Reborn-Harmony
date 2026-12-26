#include "game/cards/delicious/DeliciousCards.h"
#include "game/core/BattleEventBus.h"
#include "game/core/BattleWorld.h"
#include "game/core/BehaviorRegistry.h"
#include "game/systems/SpriteAnimSystem.h"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <string>
#include <unordered_set>
#include <vector>

namespace fvm {

namespace {

constexpr float kPi = 3.14159265358979323846f;
constexpr float kDegToRad = kPi / 180.0f;

// Steps CardBase status ailments / wake timer without running CardBase's generic
// attackTimer cycle so cards can run authentic windup -> sub-frame fire -> instant Idle.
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

// ==================== Shared helpers ====================

struct PendingBulletConfig {
    bool active = false;
    int shape = 0;
    int startCol = -1;
    int targetRow = -1;
    int centerCol = -1;
    int centerRow = -1;
    bool poison = false;
};

PendingBulletConfig g_pendingBullet{};

EntityId SpawnConfiguredBullet(BattleWorld& world, const std::string& bulletId,
                               float bx, float by, int row, float damage,
                               DamageType dmgType, const PendingBulletConfig& cfg) {
    g_pendingBullet = cfg;
    g_pendingBullet.active = true;
    const EntityId id = world.SpawnBullet(bulletId, bx, by, row, damage, dmgType);
    g_pendingBullet.active = false;
    return id;
}

std::string ShapeSprite(const char* base, int shape, int maxExistingShape = 2) {
    if (shape <= 0 || maxExistingShape <= 0) {
        return std::string(base);
    }
    const int s = shape > maxExistingShape ? maxExistingShape : shape;
    if (s == 1) {
        return std::string(base) + "_1";
    }
    if (s >= 2) {
        return std::string(base) + "_2";
    }
    return std::string(base);
}

bool IsDaytime(const BattleWorld& world) {
    return world.GetTimeFeature() == LevelTimeFeature::Daytime;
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

void ClearLaddersInBlast(BattleWorld& world, float cx, int centerRow,
                         const BombRect* rects, size_t count) {
    const int rows = world.GetRows();
    const int cols = world.GetCols();
    for (int r = 0; r < rows; ++r) {
        for (int c = 0; c < cols; ++c) {
            GridCell* cell = world.GetCellMutable(c, r);
            if (!cell || !cell->hasLadder) {
                continue;
            }
            const WorldPos p = world.GridToWorld(c, r);
            bool hit = false;
            for (size_t i = 0; i < count; ++i) {
                if (std::fabs(p.x - cx) < rects[i].xRadius &&
                    std::abs(r - centerRow) <= rects[i].rowRadius) {
                    hit = true;
                    break;
                }
            }
            if (hit) {
                cell->hasLadder = false;
            }
        }
    }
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

// Upstream enemies whose Step_2.gml clears ice_timer = 0 (chill/slowdown immune).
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

bool CanFlourSackHit(const BattleWorld& world, const EnemyBase& e, int targetRow) {
    if (e.feature == TargetFeature::Underground || e.state == EnemyState::Dig) {
        return false;
    }
    if (IsStealthedGhost(world, e)) {
        return false;
    }
    if (e.feature == TargetFeature::Air) {
        // Upstream v3.0.0 fix: flour_sack can detect & squash bat_mouse swooping onto its lane.
        if (e.enemyId == "bat_mouse") {
            const float rowY = world.GridToWorld(0, targetRow).y;
            return std::fabs(e.y - rowY) <= 85.0f;
        }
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

void ApplyFruitTartBonus(BattleWorld& world, BulletBase& b) {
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

void ApplyCherryPuddingBounce(BattleWorld& world, BulletBase& b) {
    if (!b.collidesBounce || b.bounced) {
        return;
    }
    const int clampedRow =
        (world.GetRows() > 0) ? std::clamp(b.row, 0, world.GetRows() - 1) : 0;
    const float laneY =
        (world.GetRows() > 0) ? world.GridToWorld(0, clampedRow).y : b.y;
    const GridCoord gc = world.WorldToGrid(b.x, laneY);
    if (!gc.valid) {
        return;
    }
    for (const auto& up : world.GetCards()) {
        const CardBase* c = up.get();
        if (!c || !c->alive || c->cardId != "cherry_pudding") {
            continue;
        }
        if (c->gridRow == b.row && c->gridCol == gc.col) {
            b.vx = -b.vx;
            const float bonus = (c->atk > 0.0f) ? c->atk : ((c->shape >= 2) ? 4.0f : 3.0f);
            b.damage += bonus;
            b.bounced = true;
            break;
        }
    }
}

// ==================== Bullets ====================

class StraightBullet : public BulletBase {
public:
    StraightBullet(std::string spr, float speed, DamageType dmgType, bool canIgnite,
                   int maxBurnCount = 1, int burnDamageLevel = 1)
        : initSpr_(std::move(spr)), initSpeed_(speed), initDmgType_(dmgType),
          canIgnite_(canIgnite), initMaxBurn_(maxBurnCount),
          initBurnDamageLevel_(burnDamageLevel) {}

    void OnCreate(BattleWorld& /*world*/) override {
        spriteName = initSpr_;
        moveSpeed = initSpeed_;
        vx = initSpeed_;
        vy = 0.0f;
        damageType = initDmgType_;
        collidesEnemy = true;
        collidesObstacle = true;
        collidesBrazier = canIgnite_;
        collidesBounce = true;
        maxBurn = initMaxBurn_;
        burnDamageLevel = initBurnDamageLevel_;
        if (maxBurn >= 2) {
            burnDamageLevel = 2;
        }
    }

    void OnStep(BattleWorld& world) override {
        BulletBase::OnStep(world);
        if (alive) {
            SpriteAnimSystem::SetBulletVisualTransform(
                id, (vx < 0.0f) ? kPi : 0.0f, 1.0f, 1.0f);
        }
    }

    void OnHitEnemy(BattleWorld& world, EnemyBase& enemy) override {
        const bool fireHit = (damageType == DamageType::Fire);
        const bool iceHit = (damageType == DamageType::Ice);
        BulletBase::OnHitEnemy(world, enemy);
        if (iceHit && IsSlowdownImmuneEnemy(enemy)) {
            enemy.iceTimer = 0;
            enemy.isSlowdown = false;
        }
        BattleEventBus::Instance().EmitSfx(
            fireHit ? "snd_fire_hit" : "snd_hit1", 0.55f);
        BattleEventBus::Instance().EmitVfx(
            fireHit ? "spr_fire_bullet_effect"
                    : (iceHit ? "spr_icelongbao_bullet_effect"
                              : "spr_xiaolongbao_bullet_effect"),
            x, y, 1.5f, fireHit ? 25 : (iceHit ? 20 : 12));
    }

private:
    std::string initSpr_;
    float initSpeed_ = 9.0f;
    DamageType initDmgType_ = DamageType::Normal;
    bool canIgnite_ = true;
    int initMaxBurn_ = 1;
    int initBurnDamageLevel_ = 1;
};

class CoffeeCupBullet : public BulletBase {
public:
    void OnCreate(BattleWorld& world) override {
        spriteName = "spr_coffeecup_bullet";
        damageType = DamageType::Normal;
        moveSpeed = 8.0f;
        vx = 8.0f;
        vy = 0.0f;
        collidesEnemy = false;
        collidesBounce = true;
        shape_ = g_pendingBullet.active ? g_pendingBullet.shape : 0;
        int startCol = -1;
        if (g_pendingBullet.active && g_pendingBullet.startCol >= 0) {
            startCol = g_pendingBullet.startCol;
        } else {
            startCol = world.WorldToGrid(x, y).col;
        }
        if (startCol < 0) {
            startCol = 0;
        }
        if (shape_ < 2) {
            maxX_ = kGridOffsetX + static_cast<float>(startCol + 4) * kGridCellSizeX;
        } else {
            maxX_ = 100000.0f;
        }
    }

    void OnStep(BattleWorld& world) override {
        if (world.IsPaused() || !alive) {
            return;
        }
        ++timer;
        x += vx;
        ApplyCherryPuddingBounce(world, *this);
        SpriteAnimSystem::SetBulletVisualTransform(
            id, (vx < 0.0f) ? kPi : 0.0f, 1.0f, 1.0f);
        if (shape_ < 2 && (disabled_ || (!bounced && x >= maxX_))) {
            if (!disabled_) {
                disabled_ = true;
                collidesEnemy = false;
            }
            ++fadeTimer_;
            if (fadeTimer_ >= 10) {
                alive = false;
            }
            return;
        }
        EnemyBase* hit = nullptr;
        for (const auto& up : world.GetEnemies()) {
            EnemyBase* e = up.get();
            if (!e || !e->alive || e->hp <= 0.0f || e->gridRow != row) {
                continue;
            }
            if (!CanHitNormal(world, *e, false)) {
                continue;
            }
            if (std::fabs(x - e->x) <= 48.0f) {
                if (hit == nullptr || e->x < hit->x) {
                    hit = e;
                }
            }
        }
        if (hit != nullptr) {
            BulletBase::OnHitEnemy(world, *hit);
            BattleEventBus::Instance().EmitSfx("snd_hit1", 0.55f);
            BattleEventBus::Instance().EmitVfx("spr_coffeecup_bullet_effect", x, y, 1.4f, 30);
        }
        if (IsOutOfBounds()) {
            alive = false;
        }
    }

private:
    int shape_ = 0;
    float maxX_ = 100000.0f;
    bool disabled_ = false;
    int fadeTimer_ = 0;
};

class CoffeePotBullet : public BulletBase {
public:
    void OnCreate(BattleWorld& /*world*/) override {
        shape_ = g_pendingBullet.active ? g_pendingBullet.shape : 0;
        spriteName = (shape_ >= 2) ? "spr_coffeepot_bullet_2" : "spr_coffeepot_bullet";
        damageType = DamageType::Pierce;
        moveSpeed = 10.5f;
        vx = 10.5f;
        vy = 0.0f;
        collidesEnemy = false;
        collidesBrazier = false;
        startX_ = x;
        maxDist_ = (shape_ >= 2) ? 100000.0f : 4.2f * kGridCellSizeX;
    }

    void OnStep(BattleWorld& world) override {
        if (world.IsPaused() || !alive) {
            return;
        }
        ++timer;
        x += vx;
        for (const auto& up : world.GetEnemies()) {
            EnemyBase* e = up.get();
            if (!e || !e->alive || e->hp <= 0.0f || e->gridRow != row) {
                continue;
            }
            if (!CanHitNormal(world, *e)) {
                continue;
            }
            if (hitIds_.count(e->id) > 0) {
                continue;
            }
            if (std::fabs(e->x - x) <= 44.0f) {
                hitIds_.insert(e->id);
                e->OnTakeDamage(world, damage, DamageType::Pierce);
            }
        }
        if ((x - startX_) > maxDist_ || IsOutOfBounds()) {
            alive = false;
        }
    }

private:
    int shape_ = 0;
    float startX_ = 0.0f;
    float maxDist_ = 0.0f;
    std::unordered_set<EntityId> hitIds_;
};

class TripleWineRackBullet : public BulletBase {
public:
    void OnCreate(BattleWorld& world) override {
        spriteName = "spr_triplewinerack_bullet";
        collidesEnemy = true;
        collidesBrazier = true;
        collidesBounce = true;
        collidesObstacle = false;
        maxBurn = 1;
        burnDamageLevel = 1;
        moveSpeed = 8.0f;
        vx = 8.0f;
        vy = 0.0f;
        if (g_pendingBullet.active && g_pendingBullet.targetRow >= 0) {
            targetRow_ = g_pendingBullet.targetRow;
        } else {
            targetRow_ = row;
        }
        if (targetRow_ < 0 || targetRow_ >= world.GetRows()) {
            targetRow_ = row;
        }
        targetY_ = world.GridToWorld(0, targetRow_).y - 53.0f;
    }

    void OnUpdateMovement(BattleWorld& /*world*/) override {
        const float dy = (targetY_ - y) * 0.15f;
        x += vx;
        y += dy;
        if (std::fabs(y - targetY_) < 30.0f) {
            row = targetRow_;
        }
        SpriteAnimSystem::SetBulletVisualTransform(id, std::atan2(dy, vx), 1.0f, 1.0f);
    }

    void OnHitEnemy(BattleWorld& world, EnemyBase& enemy) override {
        const bool fireHit = (damageType == DamageType::Fire);
        BulletBase::OnHitEnemy(world, enemy);
        BattleEventBus::Instance().EmitSfx(
            fireHit ? "snd_fire_hit" : "snd_hit1", 0.55f);
        BattleEventBus::Instance().EmitVfx(
            fireHit ? "spr_fire_bullet_effect" : "spr_triplewinerack_bullet_effect",
            x, y, 1.5f, fireHit ? 25 : 30);
    }

private:
    int targetRow_ = 0;
    float targetY_ = 0.0f;
};

class SaladPultBullet : public BulletBase {
public:
    void OnCreate(BattleWorld& world) override {
        spriteName = "spr_saladpult_bullet";
        damageType = DamageType::Lobbed;
        usesAtkBonus = true;
        collidesEnemy = false;
        vx = 0.0f;
        vy = 0.0f;
        moveSpeed = 0.0f;
        shape_ = g_pendingBullet.active ? g_pendingBullet.shape : 0;
        startX_ = x;
        startY_ = y;
        rowY_ = world.GridToWorld(0, row).y;
        EnemyBase* target = FindNearestRowTarget(world, row, x - 20.0f, 1200.0f, true);
        if (target) {
            const float rawDist = std::max(60.0f, target->x - startX_);
            flightFrames_ = std::clamp(30.0f + (rawDist / 1000.0f) * 45.0f, 30.0f, 60.0f);
            targetX_ = std::max(startX_ + 30.0f,
                                target->x - target->moveSpeed * flightFrames_ * 0.45f);
        } else {
            flightFrames_ = 45.0f;
            targetX_ = startX_ + 420.0f;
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
        ApplyFruitTartBonus(world, *this);
        if (!redirected_) {
            elapsed_ += 1.0f;
            const float t = std::clamp(elapsed_ / flightFrames_, 0.0f, 1.0f);
            x = startX_ + (targetX_ - startX_) * t;
            const float impactBaseY = rowY_ - 45.0f;
            const float linearY = startY_ + (impactBaseY - startY_) * t;
            const float arc = 4.0f * 110.0f * t * (1.0f - t);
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
                if (std::fabs(x - e->x) <= 48.0f) {
                    if (hit == nullptr || e->x < hit->x) {
                        hit = e;
                    }
                }
            }
            if (hit != nullptr) {
                HitPrimary(world, *hit);
                return;
            }
            if (elapsed_ >= flightFrames_) {
                x = targetX_;
                y = rowY_;
                Splash(world, x, y);
            }
            return;
        }

        elapsed_ += 1.0f;
        const float t = std::clamp(elapsed_ / redirectFrames_, 0.0f, 1.0f);
        x = redirectStartX_ + (landingX_ - redirectStartX_) * t;
        const float linearY = redirectStartY_ + (rowY_ - redirectStartY_) * t;
        const float arc = 4.0f * 65.0f * t * (1.0f - t);
        y = linearY - arc;
        if (elapsed_ >= redirectFrames_) {
            x = landingX_;
            y = rowY_;
            Splash(world, x, y);
        }
    }

private:
    void HitPrimary(BattleWorld& world, EnemyBase& enemy) {
        enemy.OnTakeDamage(world, damage, DamageType::Lobbed);
        primaryHitId_ = enemy.id;
        BattleEventBus::Instance().EmitVfx(
            "spr_saladpult_bullet_effect", enemy.x, enemy.y, 1.4f, 20);
        redirected_ = true;
        redirectStartX_ = x;
        redirectStartY_ = y;
        landingX_ = enemy.x + kGridCellSizeX;
        redirectFrames_ = 22.0f;
        elapsed_ = 0.0f;
        collidesEnemy = false;
    }

    void Splash(BattleWorld& world, float sx, float sy) {
        const float ratio = (shape_ >= 1) ? 0.8f : 0.5f;
        const float splashDmg = damage * ratio;
        const float r2 = 200.0f * 200.0f;
        for (const auto& up : world.GetEnemies()) {
            EnemyBase* e = up.get();
            if (!e || !e->alive || e->hp <= 0.0f) {
                continue;
            }
            if (e->gridRow != row || e->id == primaryHitId_) {
                continue;
            }
            if (!CanHitThrow(world, *e)) {
                continue;
            }
            const float dx = e->x - sx;
            const float dy = e->y - sy;
            if (dx * dx + dy * dy <= r2) {
                e->OnTakeDamage(world, splashDmg, DamageType::Lobbed);
            }
        }
        BattleEventBus::Instance().EmitSfx("snd_salad_pilt_splash", 0.65f);
        BattleEventBus::Instance().EmitVfx(
            "spr_saladpult_bullet_effect", sx, sy, 1.4f, 20);
        alive = false;
    }

    int shape_ = 0;
    float startX_ = 0.0f;
    float startY_ = 0.0f;
    float targetX_ = 0.0f;
    float rowY_ = 0.0f;
    float flightFrames_ = 45.0f;
    float elapsed_ = 0.0f;
    bool redirected_ = false;
    EntityId primaryHitId_ = kInvalidEntityId;
    float redirectStartX_ = 0.0f;
    float redirectStartY_ = 0.0f;
    float landingX_ = 0.0f;
    float redirectFrames_ = 22.0f;
};

class StinkyTofuBullet : public BulletBase {
public:
    void OnCreate(BattleWorld& world) override {
        shape_ = g_pendingBullet.active ? g_pendingBullet.shape : 0;
        poison_ = g_pendingBullet.active ? g_pendingBullet.poison : true;
        spriteName = poison_ ? "spr_stinkytofupult_bullet_poison"
                             : "spr_stinkytofupult_bullet_normal";
        damageType = DamageType::Lobbed;
        usesAtkBonus = true;
        collidesEnemy = false;
        vx = 0.0f;
        vy = 0.0f;
        moveSpeed = 0.0f;
        startX_ = x;
        startY_ = y;
        rowY_ = world.GridToWorld(0, row).y;
        EnemyBase* target = FindNearestRowTarget(world, row, x - 20.0f, 1200.0f, true);
        if (target) {
            const float rawDist = std::max(60.0f, target->x - startX_);
            flightFrames_ = std::clamp(30.0f + (rawDist / 1000.0f) * 45.0f, 30.0f, 60.0f);
            targetX_ = std::max(startX_ + 30.0f,
                                target->x - target->moveSpeed * flightFrames_ * 0.45f);
        } else {
            flightFrames_ = 45.0f;
            targetX_ = startX_ + 420.0f;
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
        ApplyFruitTartBonus(world, *this);
        elapsed_ += 1.0f;
        const float t = std::clamp(elapsed_ / flightFrames_, 0.0f, 1.0f);
        x = startX_ + (targetX_ - startX_) * t;
        const float impactBaseY = rowY_ - 45.0f;
        const float linearY = startY_ + (impactBaseY - startY_) * t;
        const float arc = 4.0f * 110.0f * t * (1.0f - t);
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
            if (std::fabs(x - e->x) <= 48.0f) {
                if (hit == nullptr || e->x < hit->x) {
                    hit = e;
                }
            }
        }
        if (hit != nullptr) {
            hit->OnTakeDamage(world, damage, DamageType::Lobbed);
            const GridCoord gp = world.WorldToGrid(hit->x, hit->y);
            SpawnLanding(world, hit->x, hit->y, gp);
            alive = false;
            return;
        }
        if (elapsed_ >= flightFrames_) {
            x = targetX_;
            y = rowY_;
            const GridCoord gp = world.WorldToGrid(x, rowY_);
            SpawnLanding(world, x, rowY_, gp);
            alive = false;
        }
    }

private:
    void SpawnLanding(BattleWorld& world, float lx, float ly, GridCoord gp) {
        if (!poison_) {
            BattleEventBus::Instance().EmitVfx(
                "spr_saladpult_bullet_effect", lx, ly, 1.3f, 20);
            return;
        }
        const float ratio = (shape_ >= 1) ? 0.5f : 0.35f;
        const float poolDmg = damage * ratio;
        int prow = gp.row;
        int pcol = gp.col;
        float cx = lx;
        float cy = ly;
        if (world.IsInsideGrid(pcol, prow)) {
            const WorldPos center = world.GridToWorld(pcol, prow);
            cx = center.x;
            cy = center.y;
        } else {
            prow = row;
            pcol = world.WorldToGrid(lx, ly).col;
            const WorldPos center = world.GridToWorld(0, prow);
            cy = center.y;
            if (world.IsInsideGrid(pcol, prow)) {
                const WorldPos p2 = world.GridToWorld(pcol, prow);
                cx = p2.x;
                cy = p2.y;
            }
        }
        PendingBulletConfig cfg{};
        cfg.shape = shape_;
        cfg.centerRow = prow;
        cfg.centerCol = pcol;
        SpawnConfiguredBullet(world, "stinkytofupult_bullet_effect",
                              cx, cy, prow, poolDmg, DamageType::Lobbed, cfg);
        BattleEventBus::Instance().EmitVfx(
            "spr_stinkytofupult_bullet_effect", cx, cy, 1.7f, 75);
    }

    int shape_ = 0;
    bool poison_ = true;
    float startX_ = 0.0f;
    float startY_ = 0.0f;
    float targetX_ = 0.0f;
    float rowY_ = 0.0f;
    float flightFrames_ = 45.0f;
    float elapsed_ = 0.0f;
};

class StinkyTofuPoolBullet : public BulletBase {
public:
    void OnCreate(BattleWorld& world) override {
        collidesEnemy = false;
        vx = 0.0f;
        vy = 0.0f;
        moveSpeed = 0.0f;
        damageType = DamageType::Lobbed;
        usesAtkBonus = false;
        spriteName = "spr_stinkytofupult_bullet_effect";
        centerRow_ = (g_pendingBullet.active && g_pendingBullet.centerRow >= 0)
                         ? g_pendingBullet.centerRow
                         : row;
        centerCol_ = (g_pendingBullet.active && g_pendingBullet.centerCol >= 0)
                         ? g_pendingBullet.centerCol
                         : world.WorldToGrid(x, y).col;
        row = centerRow_;
        if (damage <= 0.0f) {
            damage = 1.0f;
        }
    }

    void OnStep(BattleWorld& world) override {
        if (world.IsPaused() || !alive) {
            return;
        }
        ++timer;
        if (timer <= 180 && (timer % 60 == 30)) {
            const float r2 = 200.0f * 200.0f;
            for (const auto& up : world.GetEnemies()) {
                EnemyBase* e = up.get();
                if (!e || !e->alive || e->hp <= 0.0f) {
                    continue;
                }
                if (std::abs(e->gridRow - centerRow_) > 1) {
                    continue;
                }
                if (!CanHitThrow(world, *e)) {
                    continue;
                }
                const float dx = e->x - x;
                const float dy = e->y - y;
                if (dx * dx + dy * dy < r2) {
                    e->OnTakeDamage(world, damage, DamageType::Lobbed);
                }
            }
        }
        if (timer > 180) {
            alive = false;
        }
    }

private:
    int centerRow_ = 0;
    int centerCol_ = 0;
};

class BurnFieldBullet : public BulletBase {
public:
    void OnCreate(BattleWorld& world) override {
        collidesEnemy = false;
        vx = 0.0f;
        vy = 0.0f;
        moveSpeed = 0.0f;
        damageType = DamageType::Fire;
        usesAtkBonus = false;
        spriteName = "spr_burn_effect";
        centerRow_ = (g_pendingBullet.active && g_pendingBullet.centerRow >= 0)
                         ? g_pendingBullet.centerRow
                         : row;
        centerCol_ = (g_pendingBullet.active && g_pendingBullet.centerCol >= 0)
                         ? g_pendingBullet.centerCol
                         : world.WorldToGrid(x, y).col;
        row = centerRow_;
        if (damage <= 0.0f) {
            damage = 1.0f;
        }
    }

    void OnStep(BattleWorld& world) override {
        if (world.IsPaused() || !alive) {
            return;
        }
        ++timer;
        // 60 ticks total (timer = 3, 6, ..., 180). With tickDmg = atk / 120.0f,
        // total flame damage over 3s equals exact 50% of coke_bomb damage.
        if (timer <= 180 && (timer % 3 == 0)) {
            for (const auto& up : world.GetEnemies()) {
                EnemyBase* e = up.get();
                if (!e || !e->alive || e->hp <= 0.0f) {
                    continue;
                }
                const GridCoord eg = world.WorldToGrid(e->x, e->y);
                const int er = eg.valid ? eg.row : e->gridRow;
                const int ec = eg.valid ? eg.col : e->gridCol;
                if (std::abs(er - centerRow_) <= 1 &&
                    std::abs(ec - centerCol_) <= 1) {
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
        if (timer > 180) {
            alive = false;
        }
    }

private:
    int centerRow_ = 0;
    int centerCol_ = 0;
};

class IceSlowdownFieldBullet : public BulletBase {
public:
    void OnCreate(BattleWorld& world) override {
        collidesEnemy = false;
        vx = 0.0f;
        vy = 0.0f;
        moveSpeed = 0.0f;
        damageType = DamageType::Ice;
        usesAtkBonus = false;
        spriteName = "spr_xiaoming_ice";
        centerRow_ = (g_pendingBullet.active && g_pendingBullet.centerRow >= 0)
                         ? g_pendingBullet.centerRow
                         : row;
        centerCol_ = (g_pendingBullet.active && g_pendingBullet.centerCol >= 0)
                         ? g_pendingBullet.centerCol
                         : world.WorldToGrid(x, y).col;
        row = centerRow_;
    }

    void OnStep(BattleWorld& world) override {
        if (world.IsPaused() || !alive) {
            return;
        }
        ++timer;
        if (timer <= 300 && (timer % 30 == 5)) {
            for (const auto& up : world.GetEnemies()) {
                EnemyBase* e = up.get();
                if (!e || !e->alive || e->hp <= 0.0f) {
                    continue;
                }
                if (IsSlowdownImmuneEnemy(*e)) {
                    continue;
                }
                if (std::abs(e->gridRow - centerRow_) <= 2 &&
                    std::fabs(e->x - x) < 320.0f) {
                    e->iceTimer = std::max(e->iceTimer, 600);
                    e->isSlowdown = true;
                }
            }
        }
        if (timer >= 300) {
            alive = false;
        }
    }

private:
    int centerRow_ = 0;
    int centerCol_ = 0;
};

// ==================== Cards ====================

class SmallFireCard : public CardBase {
public:
    void OnCreate(BattleWorld& world) override {
        CardBase::OnCreate(world);
        spriteName = ShapeSprite("spr_small_fire", shape, 2);
        if (originCycle <= 0) {
            originCycle = 1440;
            cycle = 1440;
        }
        firstProduced_ = false;
        firstElapsed_ = 0;
    }

    void OnStep(BattleWorld& world) override {
        if (world.IsPaused()) {
            return;
        }
        // If refreshed by ice_cream before first production completes, switch to periodic mode.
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
            const int totalFirst = 60 + windup; // first_produce_delay(60) + attack_anim(18)*flash_speed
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
        const int curCycle = std::max(windup + 1, cycle > 0 ? cycle : 1440);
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
        const int fp = flameProduce > 0 ? flameProduce : 25;
        const float dropX = x + static_cast<float>(world.NextRandomInt(-20, 20));
        world.SpawnFlame(dropX, y - 34.0f, y + 12.0f, fp);
        if (shape >= 2) {
            const float dropX2 = x + static_cast<float>(world.NextRandomInt(-20, 20));
            world.SpawnFlame(dropX2, y - 34.0f, y + 12.0f, fp);
        }
        flashValue = 120.0f;
    }

private:
    bool firstProduced_ = false;
    int firstElapsed_ = 0;
};

class GobletLampCard : public CardBase {
public:
    void OnCreate(BattleWorld& world) override {
        CardBase::OnCreate(world);
        spriteName = ShapeSprite("spr_goblet_lamp", shape, 2);
        if (originCycle <= 0) {
            originCycle = 1440;
            cycle = 1440;
        }
        firstProduced_ = false;
        firstElapsed_ = 0;
        growTimer_ = 0;
        growAnimRemaining_ = 0;
        grown_ = false;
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
        const int growTarget =
            (range >= 600.0f && range < 5400.0f) ? static_cast<int>(std::round(range)) : (90 * 60);
        if (!grown_) {
            ++growTimer_;
            if (growTimer_ >= growTarget) {
                grown_ = true;
                growAnimRemaining_ = 6 * flashSpd;
                state = CardState::Grow;
                BattleEventBus::Instance().EmitSfx("snd_goblet_lamp_grow", 0.7f);
                flashValue = 180.0f;
            }
        }
        if (growAnimRemaining_ > 0) {
            --growAnimRemaining_;
            state = (growAnimRemaining_ > 0) ? CardState::Grow : CardState::Idle;
            return;
        }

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

        const int curCycle = std::max(windup + 1, cycle > 0 ? cycle : 1440);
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
        const int fp = flameProduce > 0 ? flameProduce : 25;
        const int val = grown_ ? fp : std::max(5, fp - 10);
        const float dropX = x + static_cast<float>(world.NextRandomInt(-18, 18));
        world.SpawnFlame(dropX, y - 30.0f, y + 10.0f, val);
        if (shape >= 2) {
            const float dropX2 = x + static_cast<float>(world.NextRandomInt(-18, 18));
            world.SpawnFlame(dropX2, y - 30.0f, y + 10.0f, val);
        }
        flashValue = 100.0f;
    }

private:
    bool firstProduced_ = false;
    int firstElapsed_ = 0;
    int growTimer_ = 0;
    int growAnimRemaining_ = 0;
    bool grown_ = false;
};

class LongBaoCard : public CardBase {
public:
    LongBaoCard(std::string spr, std::string bulletId, DamageType dmgType,
                bool doubleShot, bool isIce)
        : spr_(std::move(spr)), bulletId_(std::move(bulletId)),
          dmgType_(dmgType), doubleShot_(doubleShot), isIce_(isIce) {}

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
        const float maxDist = 10.5f * kGridCellSizeX;
        if (FindNearestRowTarget(world, gridRow, x - 20.0f, maxDist, false) == nullptr) {
            attackTimer = 0;
            firedFirst_ = false;
            state = CardState::Idle;
            return;
        }
        const int effFlash = (!isIce_ && isSlowdown) ? 10 : 5;
        const int atkFrames = doubleShot_ ? 11 : 7;
        const int windup = atkFrames * effFlash;
        const int curCycle = std::max(windup + 1, cycle > 0 ? cycle : 90);
        if (attackTimer < curCycle - windup) {
            ++attackTimer;
            firedFirst_ = false;
            state = CardState::Idle;
        } else if (attackTimer < curCycle) {
            ++attackTimer;
            state = CardState::Attack;
            if (doubleShot_ && !firedFirst_ && attackTimer >= curCycle - 20) {
                firedFirst_ = true;
                FireVolley(world);
            }
        } else {
            if (doubleShot_ && !firedFirst_) {
                FireVolley(world);
            }
            FireVolley(world);
            attackTimer = 0;
            firedFirst_ = false;
            state = CardState::Idle;
        }
    }

    void OnAttack(BattleWorld& world) override {
        const float maxDist = 10.5f * kGridCellSizeX;
        if (FindNearestRowTarget(world, gridRow, x - 20.0f, maxDist, false) == nullptr) {
            return;
        }
        FireVolley(world);
        if (doubleShot_) {
            FireVolley(world);
        }
    }

private:
    void FireVolley(BattleWorld& world) {
        // Upstream obj_xiao_long_bao/Other_11.gml: (x + 40, drawY - 75); drawY = y + 22 -> y - 53.
        world.SpawnBullet(bulletId_, x + 40.0f, y - 53.0f, gridRow,
                          atk > 0.0f ? atk : 10.0f, dmgType_);
        BattleEventBus::Instance().EmitSfx("snd_shot", 0.65f);
    }

    std::string spr_;
    std::string bulletId_;
    DamageType dmgType_ = DamageType::Normal;
    bool doubleShot_ = false;
    bool isIce_ = false;
    bool firedFirst_ = false;
};

class TripleWineRackCard : public CardBase {
public:
    void OnCreate(BattleWorld& world) override {
        CardBase::OnCreate(world);
        spriteName = ShapeSprite("spr_triple_wine_rack", shape, 2);
    }

    void OnStep(BattleWorld& world) override {
        if (world.IsPaused()) {
            return;
        }
        if (!StepCardStatusAndCheckCanAct(*this, world)) {
            return;
        }
        if (!HasThreeLaneTarget(world)) {
            attackTimer = 0;
            firedFirst_ = false;
            state = CardState::Idle;
            return;
        }
        const int effFlash = isSlowdown ? 10 : 5;
        const int windup = 9 * effFlash;
        const int curCycle = std::max(windup + 1, cycle > 0 ? cycle : 90);
        const float dmg = atk > 0.0f ? atk : 10.0f;
        const float midY = world.GridToWorld(0, gridRow).y - 53.0f;
        if (attackTimer < curCycle - windup) {
            ++attackTimer;
            firedFirst_ = false;
            state = CardState::Idle;
        } else if (attackTimer < curCycle) {
            ++attackTimer;
            state = CardState::Attack;
            if (shape >= 2 && !firedFirst_ && attackTimer >= curCycle - 20) {
                firedFirst_ = true;
                FireVolley(world, midY, dmg, false);
                BattleEventBus::Instance().EmitSfx("snd_shot", 0.65f);
            }
        } else {
            if (shape >= 2 && !firedFirst_) {
                FireVolley(world, midY, dmg, false);
            }
            FireVolley(world, midY, dmg, shape == 1);
            BattleEventBus::Instance().EmitSfx("snd_shot", 0.65f);
            attackTimer = 0;
            firedFirst_ = false;
            state = CardState::Idle;
        }
    }

    void OnAttack(BattleWorld& world) override {
        if (!HasThreeLaneTarget(world)) {
            return;
        }
        const float dmg = atk > 0.0f ? atk : 10.0f;
        const float midY = world.GridToWorld(0, gridRow).y - 53.0f;
        FireVolley(world, midY, dmg, shape == 1);
        if (shape >= 2) {
            FireVolley(world, midY, dmg, false);
        }
        BattleEventBus::Instance().EmitSfx("snd_shot", 0.65f);
    }

private:
    bool HasThreeLaneTarget(BattleWorld& world) const {
        for (int dr = -1; dr <= 1; ++dr) {
            const int r = gridRow + dr;
            if (r < 0 || r >= world.GetRows()) {
                continue;
            }
            if (FindNearestRowTarget(world, r, x - 20.0f, 2200.0f, false) != nullptr) {
                return true;
            }
        }
        return false;
    }

    void FireVolley(BattleWorld& world, float midY, float dmg, bool extraMiddle) {
        SpawnLaneBullet(world, x + 40.0f, midY, gridRow, dmg);
        if (gridRow - 1 >= 0) {
            SpawnLaneBullet(world, x + 40.0f, midY, gridRow - 1, dmg);
        } else {
            SpawnLaneBullet(world, x + 40.0f - 20.0f, midY, gridRow, dmg);
        }
        if (gridRow + 1 < world.GetRows()) {
            SpawnLaneBullet(world, x + 40.0f, midY, gridRow + 1, dmg);
        } else {
            SpawnLaneBullet(world, x + 40.0f - 20.0f, midY, gridRow, dmg);
        }
        if (extraMiddle) {
            SpawnLaneBullet(world, x + 80.0f, midY, gridRow, dmg);
        }
    }

    void SpawnLaneBullet(BattleWorld& world, float bx, float by, int targetRow, float dmg) {
        PendingBulletConfig cfg{};
        cfg.shape = shape;
        cfg.targetRow = targetRow;
        SpawnConfiguredBullet(world, "triplewinerack", bx, by, gridRow,
                              dmg, DamageType::Normal, cfg);
    }

    bool firedFirst_ = false;
};

class CoffeeCupCard : public CardBase {
public:
    explicit CoffeeCupCard(bool waterTea) : waterTea_(waterTea) {}

    void OnCreate(BattleWorld& world) override {
        CardBase::OnCreate(world);
        if (waterTea_) {
            spriteName = "spr_water_tea_cup";
        } else {
            spriteName = ShapeSprite("spr_coffee_cup", shape, 2);
        }
        if (IsDaytime(world) && awakeBuffTimer <= 0) {
            if (waterTea_ || shape < 1) {
                state = CardState::Sleep;
            }
        }
    }

    void OnStep(BattleWorld& world) override {
        if (world.IsPaused()) {
            return;
        }
        if (waterTea_) {
            spriteName = "spr_water_tea_cup";
        } else {
            spriteName = ShapeSprite("spr_coffee_cup", shape, 2);
        }
        if (!StepCardStatusAndCheckCanAct(*this, world)) {
            return;
        }
        if (!HasTargetInRange(world)) {
            attackTimer = 0;
            fired_ = false;
            state = CardState::Idle;
            return;
        }
        const int baseFlash = waterTea_ ? 6 : 5;
        const int effFlash = isSlowdown ? (baseFlash * 2) : baseFlash;
        const int windup = 7 * effFlash;
        const int curCycle = std::max(windup + 1, cycle > 0 ? cycle : 90);
        if (attackTimer < curCycle - windup) {
            ++attackTimer;
            fired_ = false;
            state = CardState::Idle;
        } else if (attackTimer < curCycle) {
            ++attackTimer;
            state = CardState::Attack;
            if (!fired_ && attackTimer >= curCycle - 3 * effFlash) {
                fired_ = true;
                FirePuff(world);
            }
        } else {
            if (!fired_) {
                FirePuff(world);
            }
            attackTimer = 0;
            fired_ = false;
            state = CardState::Idle;
        }
    }

    void OnAttack(BattleWorld& world) override {
        if (!HasTargetInRange(world)) {
            return;
        }
        FirePuff(world);
    }

private:
    bool HasTargetInRange(BattleWorld& world) const {
        const int cols = world.GetCols();
        const int maxCol = (shape >= 2) ? (cols + 1) : (gridCol + 3);
        for (const auto& up : world.GetEnemies()) {
            EnemyBase* e = up.get();
            if (!e || !e->alive || e->hp <= 0.0f || e->gridRow != gridRow) {
                continue;
            }
            if (!CanHitNormal(world, *e)) {
                continue;
            }
            const GridCoord ec = world.WorldToGrid(e->x, e->y);
            if (ec.col >= gridCol && ec.col <= maxCol) {
                return true;
            }
        }
        return false;
    }

    void FirePuff(BattleWorld& world) {
        PendingBulletConfig cfg{};
        cfg.shape = shape;
        cfg.startCol = gridCol;
        // Upstream obj_coffee_cup/Other_11.gml: (x + 40, drawY - 35); drawY = y + 22 -> y - 13.
        SpawnConfiguredBullet(world, "coffeecup", x + 40.0f, y - 13.0f, gridRow,
                              atk > 0.0f ? atk : 10.0f, DamageType::Normal, cfg);
        BattleEventBus::Instance().EmitSfx("snd_coffee_cup_attack", 0.65f);
    }

    bool waterTea_ = false;
    bool fired_ = false;
};

class CoffeePotCard : public CardBase {
public:
    void OnCreate(BattleWorld& world) override {
        CardBase::OnCreate(world);
        if (IsDaytime(world) && awakeBuffTimer <= 0 && shape < 1) {
            state = CardState::Sleep;
            spriteName = "spr_coffee_pot_sleep";
        } else {
            spriteName = ShapeSprite("spr_coffee_pot", shape, 2);
        }
    }

    void OnStep(BattleWorld& world) override {
        if (world.IsPaused()) {
            return;
        }
        const bool canAct = StepCardStatusAndCheckCanAct(*this, world);
        if (!alive) {
            return;
        }
        if (state == CardState::Sleep || state == CardState::Awake) {
            spriteName = "spr_coffee_pot_sleep";
            attackTimer = 0;
            fired_ = false;
            return;
        }
        spriteName = ShapeSprite("spr_coffee_pot", shape, 2);
        if (!canAct) {
            return;
        }
        if (!HasTargetInRange(world)) {
            attackTimer = 0;
            fired_ = false;
            state = CardState::Idle;
            return;
        }
        const int effFlash = isSlowdown ? 10 : 5;
        const int windup = 12 * effFlash;
        const int curCycle = std::max(windup + 1, cycle > 0 ? cycle : 120);
        if (attackTimer < curCycle - windup) {
            ++attackTimer;
            fired_ = false;
            state = CardState::Idle;
        } else if (attackTimer < curCycle) {
            ++attackTimer;
            state = CardState::Attack;
            if (!fired_ && attackTimer >= curCycle - 9 * effFlash) {
                fired_ = true;
                FireJet(world);
            }
        } else {
            if (!fired_) {
                FireJet(world);
            }
            attackTimer = 0;
            fired_ = false;
            state = CardState::Idle;
        }
    }

    void OnAttack(BattleWorld& world) override {
        if (!HasTargetInRange(world)) {
            return;
        }
        FireJet(world);
    }

private:
    bool HasTargetInRange(BattleWorld& world) const {
        const int cols = world.GetCols();
        const int maxCol = (shape >= 2) ? (cols + 1) : (gridCol + 4);
        for (const auto& up : world.GetEnemies()) {
            EnemyBase* e = up.get();
            if (!e || !e->alive || e->hp <= 0.0f || e->gridRow != gridRow) {
                continue;
            }
            if (!CanHitNormal(world, *e)) {
                continue;
            }
            const GridCoord ec = world.WorldToGrid(e->x, e->y);
            if (ec.col >= gridCol && ec.col <= maxCol) {
                return true;
            }
        }
        return false;
    }

    void FireJet(BattleWorld& world) {
        PendingBulletConfig cfg{};
        cfg.shape = shape;
        // Upstream obj_coffee_pot/Other_11.gml: (x + 50, drawY - 75); drawY = y + 22 -> y - 53.
        SpawnConfiguredBullet(world, "coffeepot", x + 50.0f, y - 53.0f, gridRow,
                              atk > 0.0f ? atk : 10.0f, DamageType::Pierce, cfg);
        BattleEventBus::Instance().EmitSfx("snd_coffee_pot_attack", 0.65f);
    }

    bool fired_ = false;
};

class SaladPultCard : public CardBase {
public:
    void OnCreate(BattleWorld& world) override {
        CardBase::OnCreate(world);
        spriteName = ShapeSprite("spr_salad_pult", shape, 2);
    }

    void OnStep(BattleWorld& world) override {
        if (world.IsPaused()) {
            return;
        }
        if (!StepCardStatusAndCheckCanAct(*this, world)) {
            return;
        }
        if (FindNearestRowTarget(world, gridRow, x - 20.0f,
                                 10.5f * kGridCellSizeX, true) == nullptr) {
            attackTimer = 0;
            shotMask_ = 0;
            state = CardState::Idle;
            return;
        }
        const int effFlash = isSlowdown ? 10 : 5;
        const int windup = 11 * effFlash;
        const int curCycle = std::max(windup + 1, cycle > 0 ? cycle : 120);
        if (attackTimer < curCycle - windup) {
            ++attackTimer;
            shotMask_ = 0;
            state = CardState::Idle;
        } else if (attackTimer < curCycle) {
            ++attackTimer;
            state = CardState::Attack;
            if ((shotMask_ & 1) == 0 && attackTimer >= curCycle - 30) {
                shotMask_ |= 1;
                FireOne(world);
                BattleEventBus::Instance().EmitSfx("snd_throw", 0.65f);
            }
            if (shape >= 2 && (shotMask_ & 2) == 0 && attackTimer >= curCycle - 20) {
                shotMask_ |= 2;
                FireOne(world);
                BattleEventBus::Instance().EmitSfx("snd_throw", 0.65f);
            }
        } else {
            if ((shotMask_ & 1) == 0) {
                FireOne(world);
                BattleEventBus::Instance().EmitSfx("snd_throw", 0.65f);
            }
            if (shape >= 2 && (shotMask_ & 2) == 0) {
                FireOne(world);
            }
            attackTimer = 0;
            shotMask_ = 0;
            state = CardState::Idle;
        }
    }

    void OnAttack(BattleWorld& world) override {
        if (FindNearestRowTarget(world, gridRow, x - 20.0f,
                                 10.5f * kGridCellSizeX, true) == nullptr) {
            return;
        }
        FireOne(world);
        if (shape >= 2) {
            FireOne(world);
        }
        BattleEventBus::Instance().EmitSfx("snd_throw", 0.65f);
    }

private:
    void FireOne(BattleWorld& world) {
        PendingBulletConfig cfg{};
        cfg.shape = shape;
        // Upstream obj_salad_pult/Other_11.gml: (x + 40, drawY - 95); drawY = y + 22 -> y - 73.
        SpawnConfiguredBullet(world, "saladpult", x + 40.0f, y - 73.0f, gridRow,
                              atk > 0.0f ? atk : 30.0f, DamageType::Lobbed, cfg);
    }

    int shotMask_ = 0;
};

class StinkyTofuPultCard : public CardBase {
public:
    void OnCreate(BattleWorld& world) override {
        CardBase::OnCreate(world);
        spriteName = ShapeSprite("spr_stinky_tofu_pult", shape, 2);
        cooldown_ = (shape < 2) ? 480 : 300;
        cooldownTimer_ = cooldown_;
    }

    void OnStep(BattleWorld& world) override {
        if (world.IsPaused()) {
            return;
        }
        if (cooldownTimer_ < cooldown_) {
            ++cooldownTimer_;
        }
        if (!StepCardStatusAndCheckCanAct(*this, world)) {
            return;
        }
        if (FindNearestRowTarget(world, gridRow, x - 20.0f,
                                 10.5f * kGridCellSizeX, true) == nullptr) {
            attackTimer = 0;
            shotMask_ = 0;
            state = CardState::Idle;
            return;
        }
        const int effFlash = isSlowdown ? 10 : 5;
        const int windup = 7 * effFlash;
        const int curCycle = std::max(windup + 1, cycle > 0 ? cycle : 120);
        if (attackTimer < curCycle - windup) {
            ++attackTimer;
            shotMask_ = 0;
            state = CardState::Idle;
        } else if (attackTimer < curCycle) {
            if (state != CardState::Attack) {
                state = CardState::Attack;
                SpriteAnimSystem::NotifyCardAttack(
                    id, (cooldownTimer_ >= cooldown_) ? 1 : 0);
            }
            ++attackTimer;
            if ((shotMask_ & 1) == 0 && attackTimer >= curCycle - 10) {
                shotMask_ |= 1;
                FireTofu(world);
            }
        } else {
            if ((shotMask_ & 1) == 0) {
                FireTofu(world);
            }
            if (shape >= 2 && (shotMask_ & 2) == 0) {
                FireTofu(world);
            }
            attackTimer = 0;
            shotMask_ = 0;
            state = CardState::Idle;
        }
    }

    void OnAttack(BattleWorld& world) override {
        if (FindNearestRowTarget(world, gridRow, x - 20.0f,
                                 10.5f * kGridCellSizeX, true) == nullptr) {
            return;
        }
        FireTofu(world);
        if (shape >= 2) {
            FireTofu(world);
        }
    }

private:
    void FireTofu(BattleWorld& world) {
        const bool poison = (cooldownTimer_ >= cooldown_);
        if (poison) {
            cooldownTimer_ = 0;
        }
        PendingBulletConfig cfg{};
        cfg.shape = shape;
        cfg.poison = poison;
        // Upstream obj_stinky_tofu_pult/Other_11.gml: (x + 20, drawY - 125); drawY = y + 22 -> y - 103.
        SpawnConfiguredBullet(world, "stinky_tofu", x + 20.0f, y - 103.0f, gridRow,
                              atk > 0.0f ? atk : 25.0f, DamageType::Lobbed, cfg);
        BattleEventBus::Instance().EmitSfx("snd_throw", 0.65f);
    }

    int cooldown_ = 480;
    int cooldownTimer_ = 480;
    int shotMask_ = 0;
};

class ShapeWallCard : public CardBase {
public:
    ShapeWallCard(std::string base, int maxExistingShape)
        : base_(std::move(base)), maxExistingShape_(maxExistingShape) {}

    void OnCreate(BattleWorld& world) override {
        CardBase::OnCreate(world);
        spriteName = ShapeSprite(base_.c_str(), shape, maxExistingShape_);
    }

private:
    std::string base_;
    int maxExistingShape_ = 0;
};

bool g_spawningDerivedWoodenPlate = false;

class WoodenPlateCard : public CardBase {
public:
    void OnCreate(BattleWorld& world) override {
        CardBase::OnCreate(world);
        spriteName = ShapeSprite("spr_wooden_plate", shape, 2);
        if (shape < 2 || g_spawningDerivedWoodenPlate) {
            return;
        }
        g_spawningDerivedWoodenPlate = true;
        const int rows = world.GetRows();
        const int drs[2] = {-1, 1};
        for (int i = 0; i < 2; ++i) {
            const int r = gridRow + drs[i];
            if (r < 0 || r >= rows) {
                continue;
            }
            const GridCell* cell = world.GetCell(gridCol, r);
            if (!cell || cell->terrain != TerrainType::Water) {
                continue;
            }
            if (cell->cardLayers[static_cast<int>(CardLayer::Base)] != kInvalidEntityId) {
                continue;
            }
            world.SpawnCardDirect("wooden_plate", gridCol, r, shape, 0, 0);
        }
        g_spawningDerivedWoodenPlate = false;
    }
};

class MouseClipCard : public CardBase {
public:
    void OnCreate(BattleWorld& world) override {
        CardBase::OnCreate(world);
        spriteName = ShapeSprite("spr_mouse_clip", shape, 2);
        shapeFeature = "dwarf";
        armed_ = false;
        armTimer_ = (cycle > 0) ? cycle : 900;
    }

    void OnStep(BattleWorld& world) override {
        if (world.IsPaused()) {
            return;
        }
        CardBase::OnStep(world);
        if (!alive) {
            return;
        }
        if (isFrozen || isMedusaStatue || state == CardState::Sleep) {
            return;
        }
        if (!armed_) {
            --armTimer_;
            if (armTimer_ > 0) {
                return;
            }
            armed_ = true;
            state = CardState::Ready;
            BattleEventBus::Instance().EmitSfx("snd_mouse_clip_ready", 0.75f);
            flashValue = 160.0f;
        }

        bool contact = false;
        for (const auto& up : world.GetEnemies()) {
            EnemyBase* e = up.get();
            if (!e || !e->alive || e->hp <= 0.0f) {
                continue;
            }
            if (e->gridRow != gridRow) {
                continue;
            }
            if (e->feature == TargetFeature::Underground || e->state == EnemyState::Dig ||
                IsStealthedGhost(world, *e)) {
                continue;
            }
            if (shape == 0 && e->feature == TargetFeature::Air) {
                continue;
            }
            if (std::fabs(e->x - x) <= kGridCellSizeX) {
                contact = true;
                break;
            }
        }
        if (!contact) {
            return;
        }
        Explode(world);
    }

private:
    void Explode(BattleWorld& world) {
        const float dmg = atk > 0.0f ? atk : 900.0f;
        const BombRect rects[1] = {
            shape == 2 ? BombRect{200.0f, 1} : BombRect{1.5f * kGridCellSizeX, 0}};
        for (const auto& up : world.GetEnemies()) {
            EnemyBase* e = up.get();
            if (!e || !e->alive || e->hp <= 0.0f) {
                continue;
            }
            if (e->feature == TargetFeature::Underground || e->state == EnemyState::Dig) {
                continue;
            }
            if (shape == 0 && e->feature == TargetFeature::Air) {
                continue;
            }
            if (!BombInBlast(*e, x, gridRow, rects, 1)) {
                continue;
            }
            BombHitEnemy(world, *e, dmg);
        }
        BattleEventBus::Instance().EmitSfx("snd_mouse_clip_explode", 0.9f);
        BattleEventBus::Instance().EmitVfx(
            ShapeSprite("spr_mouse_clip_explode", shape, 2), x, y, 1.8f,
            (shape == 1) ? 50 : 45);
        alive = false;
    }

    bool armed_ = false;
    int armTimer_ = 900;
};

class FlourSackCard : public CardBase {
public:
    void OnCreate(BattleWorld& world) override {
        CardBase::OnCreate(world);
        spriteName = ShapeSprite("spr_flour_sack", shape, 2);
        invincible = true;
        iceTimer = 0;
        isSlowdown = false;
        frozenTimer = 0;
        isFrozen = false;
        triggered_ = false;
        squashTimer_ = 0;
        originRow_ = gridRow;
        originCol_ = gridCol;
        targetX_ = x;
    }

    void OnStep(BattleWorld& world) override {
        invincible = true;
        iceTimer = 0;
        isSlowdown = false;
        frozenTimer = 0;
        isFrozen = false;
        if (world.IsPaused()) {
            return;
        }
        CardBase::OnStep(world);
        if (!alive) {
            return;
        }
        invincible = true;
        gridRow = originRow_;
        if (triggered_) {
            if (squashTimer_ > 0) {
                --squashTimer_;
                if (squashTimer_ <= 0) {
                    Impact(world);
                }
            }
            return;
        }
        const int cells = (shape <= 0) ? 1 : ((shape == 1) ? 2 : 3);
        const float maxDist = (static_cast<float>(cells) + 0.5f) * kGridCellSizeX;
        EnemyBase* best = nullptr;
        float bestDist = 1000000.0f;
        for (const auto& up : world.GetEnemies()) {
            EnemyBase* e = up.get();
            if (!e || !e->alive || e->hp <= 0.0f || e->gridRow != originRow_) {
                continue;
            }
            if (!CanFlourSackHit(world, *e, originRow_)) {
                continue;
            }
            const GridCoord ec = world.WorldToGrid(e->x, e->y);
            const float dx = std::fabs(e->x - x);
            const bool inColRange = ec.valid && std::abs(ec.col - originCol_) <= cells;
            if ((inColRange || dx <= maxDist) && dx < bestDist) {
                bestDist = dx;
                best = e;
            }
        }
        if (best == nullptr) {
            return;
        }
        triggered_ = true;
        invincible = true;
        state = CardState::Attack;
        SpriteAnimSystem::NotifyCardAttack(id, 0);
        const float maxJump = static_cast<float>(cells) * kGridCellSizeX;
        const float clamped = std::clamp(best->x - x, -maxJump, maxJump);
        targetX_ = x + clamped;
        squashTimer_ = 20;
        BattleEventBus::Instance().EmitSfx("snd_flour_sack_find", 0.8f);
    }

private:
    void Impact(BattleWorld& world) {
        const float radius = (shape <= 0) ? 120.0f
                                           : ((shape == 1) ? 200.0f : 400.0f);
        const float dmg = atk > 0.0f ? atk : 900.0f;
        for (const auto& up : world.GetEnemies()) {
            EnemyBase* e = up.get();
            if (!e || !e->alive || e->hp <= 0.0f || e->gridRow != originRow_) {
                continue;
            }
            if (!CanFlourSackHit(world, *e, originRow_)) {
                continue;
            }
            if (std::fabs(e->x - targetX_) < radius) {
                BombHitEnemy(world, *e, dmg, false, "");
            }
        }
        BattleEventBus::Instance().EmitSfx("snd_flour_sack", 0.9f);
        BattleEventBus::Instance().EmitVfx(
            "spr_coke_bomb_explode", targetX_, y, 1.2f, 28);
        alive = false;
    }

    bool triggered_ = false;
    int squashTimer_ = 0;
    int originRow_ = 0;
    int originCol_ = 0;
    float targetX_ = 0.0f;
};

class CokeBombCard : public CardBase {
public:
    void OnCreate(BattleWorld& world) override {
        CardBase::OnCreate(world);
        spriteName = ShapeSprite("spr_coke_bomb", shape, 2);
        invincible = true;
        if (shape >= 1) {
            atk *= 1.3f;
        }
        fuse_ = 55;
    }

    void OnStep(BattleWorld& world) override {
        if (world.IsPaused()) {
            return;
        }
        invincible = true;
        CardBase::OnStep(world);
        if (!alive) {
            return;
        }
        --fuse_;
        if (fuse_ <= 0) {
            Explode(world);
        }
    }

private:
    void Explode(BattleWorld& world) {
        const float dmg = atk > 0.0f ? atk : 900.0f;
        const BombRect rects[1] = {BombRect{200.0f, 1}};
        for (const auto& up : world.GetEnemies()) {
            EnemyBase* e = up.get();
            if (!e || !e->alive || e->hp <= 0.0f) {
                continue;
            }
            if (!BombInBlast(*e, x, gridRow, rects, 1)) {
                continue;
            }
            BombHitEnemy(world, *e, dmg);
        }
        if (shape >= 2) {
            // 60 ticks over 180 frames * (dmg / 120.0f) = exact 50% of bomb damage.
            const float tickDmg = dmg / 120.0f;
            PendingBulletConfig cfg{};
            cfg.shape = shape;
            cfg.centerRow = gridRow;
            cfg.centerCol = gridCol;
            SpawnConfiguredBullet(world, "burn_effect", x, y, gridRow,
                                  tickDmg, DamageType::Fire, cfg);
        }
        ClearLaddersInBlast(world, x, gridRow, rects, 1);
        BattleEventBus::Instance().EmitSfx("snd_coke_bomb_explode", 0.95f);
        BattleEventBus::Instance().EmitVfx(
            ShapeSprite("spr_coke_bomb_explode", shape, 2), x, y, 2.0f, 28);
        alive = false;
    }

    int fuse_ = 55;
};

class IceBucketBombCard : public CardBase {
public:
    void OnCreate(BattleWorld& world) override {
        CardBase::OnCreate(world);
        spriteName = ShapeSprite("spr_ice_bucket_bomb", shape, 2);
        if (IsDaytime(world) && shape < 2 && awakeBuffTimer <= 0) {
            state = CardState::Sleep;
            spriteName = ShapeSprite("spr_ice_bucket_bomb_sleep", shape, 2);
            invincible = false;
        } else {
            invincible = true;
        }
        fuse_ = 54;
    }

    void OnStep(BattleWorld& world) override {
        if (world.IsPaused()) {
            return;
        }
        CardBase::OnStep(world);
        if (!alive) {
            return;
        }
        if (state == CardState::Sleep || state == CardState::Awake) {
            invincible = (state == CardState::Awake);
            spriteName = ShapeSprite("spr_ice_bucket_bomb_sleep", shape, 2);
            return;
        }
        invincible = true;
        spriteName = ShapeSprite("spr_ice_bucket_bomb", shape, 2);
        --fuse_;
        if (fuse_ <= 0) {
            Explode(world);
        }
    }

private:
    void Explode(BattleWorld& world) {
        const float dmg = atk > 0.0f ? atk : 10.0f;
        const int freeze = (cycle > 0) ? cycle : ((originCycle > 0) ? originCycle : 240);
        const int slowFrames = (shape >= 1) ? 1500 : 1200;
        const BombRect blastRects[1] = {BombRect{200.0f, 1}};
        std::vector<EnemyBase*> blastTargets;
        for (const auto& up : world.GetEnemies()) {
            EnemyBase* e = up.get();
            if (!e || !e->alive || e->hp <= 0.0f) {
                continue;
            }
            if (e->enemyId == "ice_residue" &&
                e->spriteName.rfind("spr_fire_residue", 0) == 0) {
                if (e->bossState == BossState::Skill2) {
                    e->timer = 0;
                    e->bossState = BossState::Stun;
                    e->stunTimer = std::max(e->stunTimer, 180);
                    e->isStun = true;
                }
            } else if (e->enemyId == "ice_residue_ball" &&
                       e->spriteName.rfind("spr_fire_residue_ball", 0) == 0) {
                e->hp = 0.0f;
                continue;
            }
            const bool inBlast = (shape >= 2) && BombInBlast(*e, x, gridRow, blastRects, 1);
            // Upstream obj_ice_bucket_bomb/Destroy_0.gml: full-screen dmg first,
            // PLUS event_inherited() 3x4 blast on shape 2 (double damage + +1500 iceTimer).
            e->OnTakeDamage(world, dmg, DamageType::TrueDamage);
            if (inBlast) {
                blastTargets.push_back(e);
            }
            if (e->hp > 0.0f) {
                if (!IsFreezeStunImmuneEnemy(*e)) {
                    e->frozenTimer = std::max(e->frozenTimer, freeze);
                    e->isFrozen = true;
                }
                if (!IsSlowdownImmuneEnemy(*e)) {
                    e->iceTimer = std::max(e->iceTimer, slowFrames);
                    e->isSlowdown = true;
                    if (inBlast) {
                        e->iceTimer += 1500;
                    }
                }
            }
        }
        if (shape >= 2) {
            for (EnemyBase* e : blastTargets) {
                if (!e || !e->alive || e->hp <= 0.0f) {
                    continue;
                }
                BombHitEnemy(world, *e, dmg, true, "spr_mouse_ice_death");
            }
        }
        BattleEventBus::Instance().EmitSfx("snd_mouse_frozen", 0.9f);
        BattleEventBus::Instance().EmitVfx(
            ShapeSprite("spr_ice_bucket_bomb_explode", shape, 2), x, y, 2.0f,
            (shape >= 1) ? 40 : 35);
        alive = false;
    }

    int fuse_ = 54;
};

class KettleBombCard : public CardBase {
public:
    void OnCreate(BattleWorld& world) override {
        CardBase::OnCreate(world);
        if (shape >= 1) {
            atk *= 1.3f;
        }
        if (IsDaytime(world) && shape < 2 && awakeBuffTimer <= 0) {
            state = CardState::Sleep;
            spriteName = ShapeSprite("spr_kettle_bomb_sleep", shape, 2);
            invincible = false;
        } else {
            spriteName = ShapeSprite("spr_kettle_bomb", shape, 2);
            invincible = true;
        }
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
        if (state == CardState::Sleep || state == CardState::Awake) {
            invincible = (state == CardState::Awake);
            spriteName = ShapeSprite("spr_kettle_bomb_sleep", shape, 2);
            return;
        }
        invincible = true;
        spriteName = ShapeSprite("spr_kettle_bomb", shape, 2);
        --fuse_;
        if (fuse_ <= 0) {
            Explode(world);
        }
    }

private:
    void Explode(BattleWorld& world) {
        const float dmg = atk > 0.0f ? atk : 900.0f;
        const BombRect rects[1] = {BombRect{320.0f, 2}};
        for (const auto& up : world.GetEnemies()) {
            EnemyBase* e = up.get();
            if (!e || !e->alive || e->hp <= 0.0f) {
                continue;
            }
            if (!BombInBlast(*e, x, gridRow, rects, 1)) {
                continue;
            }
            const bool stillAlive = BombHitEnemy(world, *e, dmg);
            if (shape >= 2 && stillAlive && !IsSlowdownImmuneEnemy(*e)) {
                e->iceTimer = std::max(e->iceTimer, 600);
                e->isSlowdown = true;
            }
        }
        if (shape >= 2) {
            PendingBulletConfig cfg{};
            cfg.shape = shape;
            cfg.centerRow = gridRow;
            cfg.centerCol = gridCol;
            SpawnConfiguredBullet(world, "kettle_slowdown_effect", x, y, gridRow,
                                  0.0f, DamageType::Ice, cfg);
        }
        ClearLaddersInBlast(world, x, gridRow, rects, 1);
        BattleEventBus::Instance().EmitSfx("snd_kettle_bomb_explode", 0.95f);
        BattleEventBus::Instance().EmitVfx(
            ShapeSprite("spr_kettle_bomb_explode", shape, 2), x, y, 2.1f, 70);
        alive = false;
    }

    int fuse_ = 40;
};

class FishboneCard : public CardBase {
public:
    void OnCreate(BattleWorld& world) override {
        CardBase::OnCreate(world);
        spriteName = "spr_fishbone";
        shapeFeature = "dwarf";
    }

    void OnStep(BattleWorld& world) override {
        if (world.IsPaused()) {
            return;
        }
        if (!StepCardStatusAndCheckCanAct(*this, world)) {
            return;
        }
        bool hasEnemy = false;
        const float r2 = 80.0f * 80.0f;
        for (const auto& up : world.GetEnemies()) {
            EnemyBase* e = up.get();
            if (!e || !e->alive || e->hp <= 0.0f || e->gridRow != gridRow) {
                continue;
            }
            if (std::fabs(e->x - x) <= 80.0f && IsVehicleEnemyId(e->enemyId)) {
                const float killDmg = std::max(900.0f, e->maxHp + e->helmetHp + e->shieldHp);
                e->OnTakeDamage(world, killDmg, DamageType::TrueDamage);
                BattleEventBus::Instance().EmitSfx("snd_hit2", 0.6f);
                // Self-destruct keeps hp > 0 so CleanupDeadEntities does not count a loss.
                alive = false;
                return;
            }
            if (CanHitNormal(world, *e)) {
                const float dx = e->x - x;
                const float dy = e->y - y;
                if (dx * dx + dy * dy <= r2) {
                    hasEnemy = true;
                }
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
        const int curCycle = std::max(windup + 1, cycle > 0 ? cycle : 60);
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
        const float dmg = atk > 0.0f ? atk : 10.0f;
        const float r2 = 80.0f * 80.0f;
        bool hitAny = false;
        for (const auto& up : world.GetEnemies()) {
            EnemyBase* e = up.get();
            if (!e || !e->alive || e->hp <= 0.0f || e->gridRow != gridRow) {
                continue;
            }
            if (!CanHitNormal(world, *e)) {
                continue;
            }
            const float dx = e->x - x;
            const float dy = e->y - y;
            if (dx * dx + dy * dy <= r2) {
                e->OnTakeDamage(world, dmg, DamageType::Pierce);
                hitAny = true;
            }
        }
        if (hitAny) {
            BattleEventBus::Instance().EmitSfx("snd_hit1", 0.55f);
        }
    }

private:
    bool stabbed_ = false;
};

} // namespace

void RegisterDeliciousCardsAndBullets() {
    auto& reg = BehaviorRegistry::Instance();

    // Bullets (idempotent overwrite on every call; no early-return guard).
    reg.RegisterBullet("xiaolongbao", []() {
        return std::make_unique<StraightBullet>(
            "spr_xiaolongbao_bullet", 9.5f, DamageType::Normal, true, 1, 1);
    });
    reg.RegisterBullet("icelongbao", []() {
        return std::make_unique<StraightBullet>(
            "spr_icelongbao_bullet", 9.5f, DamageType::Ice, true, 2, 2);
    });
    reg.RegisterBullet("coffeecup", []() {
        return std::make_unique<CoffeeCupBullet>();
    });
    reg.RegisterBullet("coffeepot", []() {
        return std::make_unique<CoffeePotBullet>();
    });
    reg.RegisterBullet("saladpult", []() {
        return std::make_unique<SaladPultBullet>();
    });
    reg.RegisterBullet("stinky_tofu", []() {
        return std::make_unique<StinkyTofuBullet>();
    });
    reg.RegisterBullet("stinkytofupult_bullet", []() {
        return std::make_unique<StinkyTofuBullet>();
    });
    reg.RegisterBullet("triplewinerack", []() {
        return std::make_unique<TripleWineRackBullet>();
    });
    reg.RegisterBullet("triplewinerack_bullet", []() {
        return std::make_unique<TripleWineRackBullet>();
    });

    // Resident field bullets.
    reg.RegisterBullet("stinkytofupult_bullet_effect", []() {
        return std::make_unique<StinkyTofuPoolBullet>();
    });
    reg.RegisterBullet("stinky_tofu_effect", []() {
        return std::make_unique<StinkyTofuPoolBullet>();
    });
    reg.RegisterBullet("stinky_tofu_poison", []() {
        return std::make_unique<StinkyTofuPoolBullet>();
    });
    reg.RegisterBullet("burn_effect", []() {
        return std::make_unique<BurnFieldBullet>();
    });
    reg.RegisterBullet("coke_bomb_burn_effect", []() {
        return std::make_unique<BurnFieldBullet>();
    });
    reg.RegisterBullet("coke_burn_field", []() {
        return std::make_unique<BurnFieldBullet>();
    });
    reg.RegisterBullet("kettle_slowdown_effect", []() {
        return std::make_unique<IceSlowdownFieldBullet>();
    });
    reg.RegisterBullet("kettle_ice_field", []() {
        return std::make_unique<IceSlowdownFieldBullet>();
    });
    reg.RegisterBullet("kettle_slowdown_field", []() {
        return std::make_unique<IceSlowdownFieldBullet>();
    });

    // 21 Delicious Island cards.
    reg.RegisterCard("small_fire", []() { return std::make_unique<SmallFireCard>(); });
    reg.RegisterCard("goblet_lamp", []() { return std::make_unique<GobletLampCard>(); });
    reg.RegisterCard("xiao_long_bao", []() {
        return std::make_unique<LongBaoCard>(
            "spr_xiao_long_bao", "xiaolongbao", DamageType::Normal, false, false);
    });
    reg.RegisterCard("double_long_bao", []() {
        return std::make_unique<LongBaoCard>(
            "spr_double_long_bao", "xiaolongbao", DamageType::Normal, true, false);
    });
    reg.RegisterCard("ice_long_bao", []() {
        return std::make_unique<LongBaoCard>(
            "spr_ice_long_bao", "icelongbao", DamageType::Ice, false, true);
    });
    reg.RegisterCard("triple_wine_rack", []() {
        return std::make_unique<TripleWineRackCard>();
    });
    reg.RegisterCard("coffee_cup", []() {
        return std::make_unique<CoffeeCupCard>(false);
    });
    reg.RegisterCard("water_tea_cup", []() {
        return std::make_unique<CoffeeCupCard>(true);
    });
    reg.RegisterCard("coffee_pot", []() {
        return std::make_unique<CoffeePotCard>();
    });
    reg.RegisterCard("salad_pult", []() {
        return std::make_unique<SaladPultCard>();
    });
    reg.RegisterCard("stinky_tofu_pult", []() {
        return std::make_unique<StinkyTofuPultCard>();
    });
    reg.RegisterCard("toast_bread", []() {
        return std::make_unique<ShapeWallCard>("spr_toast_bread", 0);
    });
    reg.RegisterCard("chocolate_bread", []() {
        return std::make_unique<ShapeWallCard>("spr_chocolate_bread", 1);
    });
    reg.RegisterCard("wooden_plate", []() {
        return std::make_unique<WoodenPlateCard>();
    });
    reg.RegisterCard("brazier", []() {
        return std::make_unique<ShapeWallCard>("spr_brazier", 2);
    });
    reg.RegisterCard("mouse_clip", []() { return std::make_unique<MouseClipCard>(); });
    reg.RegisterCard("flour_sack", []() { return std::make_unique<FlourSackCard>(); });
    reg.RegisterCard("coke_bomb", []() { return std::make_unique<CokeBombCard>(); });
    reg.RegisterCard("ice_bucket_bomb", []() {
        return std::make_unique<IceBucketBombCard>();
    });
    reg.RegisterCard("kettle_bomb", []() { return std::make_unique<KettleBombCard>(); });
    reg.RegisterCard("fishbone", []() { return std::make_unique<FishboneCard>(); });
}

} // namespace fvm
