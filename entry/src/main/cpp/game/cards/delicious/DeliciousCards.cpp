#include "game/cards/delicious/DeliciousCards.h"
#include "game/core/BattleEventBus.h"
#include "game/core/BattleWorld.h"
#include "game/core/BehaviorRegistry.h"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <string>
#include <unordered_set>
#include <vector>

namespace fvm {

namespace {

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

// Mirrors Collision_obj_brazier for horizontal straight bullets.
void ApplyBrazierIgnition(BattleWorld& world, BulletBase& b) {
    if (!b.collidesBrazier || b.burnt >= b.maxBurn) {
        return;
    }
    const GridCoord gc = world.WorldToGrid(b.x, b.y);
    for (const auto& up : world.GetCards()) {
        const CardBase* c = up.get();
        if (!c || !c->alive || (c->cardId != "brazier" && c->cardId != "brazier_taurus")) {
            continue;
        }
        if (c->gridRow != b.row || c->gridCol != gc.col) {
            continue;
        }
        if (b.brazierVisited.count(c->id) > 0) {
            continue;
        }
        b.brazierVisited.insert(c->id);
        ++b.burnt;
        const float mult = c->atk;
        if (b.maxBurn >= 2 && b.burnt < 2) {
            // First-stage ice char: normal bullet sprite, no slow, no damage bonus.
            b.damageType = DamageType::Normal;
            b.spriteName = "spr_xiaolongbao_bullet";
        } else if (b.burnt >= b.burnDamageLevel) {
            if (mult > 0.0f) {
                b.damage *= mult;
            }
            b.damageType = DamageType::Fire;
            b.spriteName = "spr_fire_bullet";
        }
        BattleEventBus::Instance().EmitSfx("snd_bullet_burnt", 0.65f);
        break;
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
        BattleEventBus::Instance().EmitVfx(ashVfx, e.x, e.y - 12.0f, 1.6f, 24);
    }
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
        collidesBrazier = canIgnite_;
        maxBurn = initMaxBurn_;
        burnDamageLevel = initBurnDamageLevel_;
        if (maxBurn >= 2) {
            burnDamageLevel = 2;
        }
    }

    void OnStep(BattleWorld& world) override {
        if (!world.IsPaused() && alive) {
            ApplyBrazierIgnition(world, *this);
        }
        BulletBase::OnStep(world);
    }

    void OnHitEnemy(BattleWorld& world, EnemyBase& enemy) override {
        const bool fireHit = (damageType == DamageType::Fire);
        BulletBase::OnHitEnemy(world, enemy);
        BattleEventBus::Instance().EmitSfx(
            fireHit ? "snd_fire_hit" : "snd_hit1", 0.55f);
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
        x += moveSpeed;
        if (shape_ < 2 && (disabled_ || x >= maxX_)) {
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
            if (e->feature == TargetFeature::Air) {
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
            if (e->feature == TargetFeature::Air) {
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
        collidesBrazier = true;
        collidesBounce = false;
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
        if (targetRow_ < 0) {
            targetRow_ = row;
        }
        if (targetRow_ >= world.GetRows()) {
            targetRow_ = row;
        }
        targetY_ = world.GridToWorld(0, targetRow_).y;
    }

    void OnUpdateMovement(BattleWorld& world) override {
        x += moveSpeed;
        y += (targetY_ - y) * 0.15f;
        if (std::fabs(y - targetY_) < 30.0f) {
            row = targetRow_;
        }
        ApplyBrazierIgnition(world, *this);
    }

    void OnHitEnemy(BattleWorld& world, EnemyBase& enemy) override {
        const bool fireHit = (damageType == DamageType::Fire);
        BulletBase::OnHitEnemy(world, enemy);
        BattleEventBus::Instance().EmitSfx(
            fireHit ? "snd_fire_hit" : "snd_hit1", 0.55f);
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
        collidesEnemy = false;
        vx = 0.0f;
        vy = 0.0f;
        moveSpeed = 0.0f;
        shape_ = g_pendingBullet.active ? g_pendingBullet.shape : 0;
        startX_ = x;
        startY_ = y;
        rowY_ = world.GridToWorld(0, row).y;
        EnemyBase* target = world.FindNearestEnemyInRow(row, x - 20.0f, 1200.0f, false);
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
    }

    void OnStep(BattleWorld& world) override {
        if (world.IsPaused() || !alive) {
            return;
        }
        ++timer;
        if (!redirected_) {
            elapsed_ += 1.0f;
            const float t = std::clamp(elapsed_ / flightFrames_, 0.0f, 1.0f);
            x = startX_ + (targetX_ - startX_) * t;
            const float arc = 4.0f * 110.0f * t * (1.0f - t);
            y = startY_ - arc;

            EnemyBase* hit = nullptr;
            for (const auto& up : world.GetEnemies()) {
                EnemyBase* e = up.get();
                if (!e || !e->alive || e->hp <= 0.0f || e->gridRow != row) {
                    continue;
                }
                if (e->feature == TargetFeature::Air) {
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
            "spr_saladpult_bullet_effect", enemy.x, enemy.y, 1.4f, 12);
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
            if (e->gridRow != row) {
                continue;
            }
            if (e->id == primaryHitId_) {
                continue;
            }
            if (e->feature == TargetFeature::Air) {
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
            "spr_saladpult_bullet_effect", sx, sy, 1.4f, 12);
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
        collidesEnemy = false;
        vx = 0.0f;
        vy = 0.0f;
        moveSpeed = 0.0f;
        startX_ = x;
        startY_ = y;
        rowY_ = world.GridToWorld(0, row).y;
        EnemyBase* target = world.FindNearestEnemyInRow(row, x - 20.0f, 1200.0f, false);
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
    }

    void OnStep(BattleWorld& world) override {
        if (world.IsPaused() || !alive) {
            return;
        }
        ++timer;
        elapsed_ += 1.0f;
        const float t = std::clamp(elapsed_ / flightFrames_, 0.0f, 1.0f);
        x = startX_ + (targetX_ - startX_) * t;
        const float arc = 4.0f * 110.0f * t * (1.0f - t);
        y = startY_ - arc;

        EnemyBase* hit = nullptr;
        for (const auto& up : world.GetEnemies()) {
            EnemyBase* e = up.get();
            if (!e || !e->alive || e->hp <= 0.0f || e->gridRow != row) {
                continue;
            }
            if (e->feature == TargetFeature::Air) {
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
                "spr_saladpult_bullet_effect", lx, ly, 1.3f, 12);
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
            "spr_stinkytofupult_bullet_effect", cx, cy, 1.7f, 36);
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
        if (timer <= 180 && (timer % 3 == 0)) {
            for (const auto& up : world.GetEnemies()) {
                EnemyBase* e = up.get();
                if (!e || !e->alive || e->hp <= 0.0f) {
                    continue;
                }
                if (std::abs(e->gridRow - centerRow_) <= 1 &&
                    std::abs(e->gridCol - centerCol_) <= 1) {
                    e->OnTakeDamage(world, damage, DamageType::Fire);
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
        const int firstDelay = 60;
        attackTimer = (cycle > firstDelay) ? (cycle - firstDelay) : 0;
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
};

class GobletLampCard : public CardBase {
public:
    void OnCreate(BattleWorld& world) override {
        CardBase::OnCreate(world);
        spriteName = ShapeSprite("spr_goblet_lamp", shape, 2);
        const int firstDelay = 60;
        attackTimer = (cycle > firstDelay) ? (cycle - firstDelay) : 0;
    }

    void OnStep(BattleWorld& world) override {
        if (!world.IsPaused()) {
            if (!grown_ && !isFrozen && !isMedusaStatue &&
                state != CardState::Sleep) {
                ++growTimer_;
                if (growTimer_ >= 90 * 60) {
                    grown_ = true;
                    BattleEventBus::Instance().EmitSfx("snd_goblet_lamp_grow", 0.7f);
                    flashValue = 180.0f;
                }
            }
        }
        CardBase::OnStep(world);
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
    int growTimer_ = 0;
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
            frozenTimer = 0;
        }
        if (world.IsPaused()) {
            return;
        }
        if (burstRemaining_ > 0 && !isFrozen && !isMedusaStatue &&
            state != CardState::Sleep) {
            --burstDelay_;
            if (burstDelay_ <= 0) {
                FireVolley(world);
                --burstRemaining_;
                burstDelay_ = 10;
            }
        }
        CardBase::OnStep(world);
    }

    void OnAttack(BattleWorld& world) override {
        const float maxDist = 10.0f * kGridCellSizeX;
        if (world.FindNearestEnemyInRow(gridRow, x - 20.0f, maxDist, false) == nullptr) {
            return;
        }
        FireVolley(world);
        if (doubleShot_) {
            burstRemaining_ = 1;
            burstDelay_ = 10;
        }
    }

private:
    void FireVolley(BattleWorld& world) {
        state = CardState::Attack;
        world.SpawnBullet(bulletId_, x + 40.0f, y - 14.0f, gridRow,
                          atk > 0.0f ? atk : 10.0f, dmgType_);
        BattleEventBus::Instance().EmitSfx("snd_shot", 0.65f);
    }

    std::string spr_;
    std::string bulletId_;
    DamageType dmgType_ = DamageType::Normal;
    bool doubleShot_ = false;
    bool isIce_ = false;
    int burstRemaining_ = 0;
    int burstDelay_ = 0;
};

class TripleWineRackCard : public CardBase {
public:
    void OnCreate(BattleWorld& world) override {
        CardBase::OnCreate(world);
        spriteName = ShapeSprite("spr_triple_wine_rack", shape, 2);
    }

    void OnAttack(BattleWorld& world) override {
        bool hasEnemy = false;
        for (int dr = -1; dr <= 1; ++dr) {
            const int r = gridRow + dr;
            if (r < 0 || r >= world.GetRows()) {
                continue;
            }
            if (world.FindNearestEnemyInRow(r, x - 20.0f, 2200.0f, false) != nullptr) {
                hasEnemy = true;
                break;
            }
        }
        if (!hasEnemy) {
            return;
        }
        const float dmg = atk > 0.0f ? atk : 10.0f;
        const float midY = world.GridToWorld(0, gridRow).y;
        FireVolley(world, midY, dmg, shape == 1);
        if (shape >= 2) {
            FireVolley(world, midY, dmg, false);
        }
        BattleEventBus::Instance().EmitSfx("snd_shot", 0.65f);
    }

private:
    void FireVolley(BattleWorld& world, float midY, float dmg, bool extraMiddle) {
        state = CardState::Attack;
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
            if (waterTea_) {
                state = CardState::Sleep;
            } else if (shape < 1) {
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
        CardBase::OnStep(world);
    }

    void OnAttack(BattleWorld& world) override {
        const int cols = world.GetCols();
        const int maxCol = (shape >= 2) ? (cols + 1) : (gridCol + 3);
        bool hasEnemy = false;
        for (const auto& up : world.GetEnemies()) {
            EnemyBase* e = up.get();
            if (!e || !e->alive || e->hp <= 0.0f || e->gridRow != gridRow) {
                continue;
            }
            if (e->feature == TargetFeature::Air) {
                continue;
            }
            const GridCoord ec = world.WorldToGrid(e->x, e->y);
            if (ec.col >= gridCol && ec.col <= maxCol) {
                hasEnemy = true;
                break;
            }
        }
        if (!hasEnemy) {
            return;
        }
        PendingBulletConfig cfg{};
        cfg.shape = shape;
        cfg.startCol = gridCol;
        SpawnConfiguredBullet(world, "coffeecup", x + 40.0f, y - 14.0f, gridRow,
                              atk > 0.0f ? atk : 10.0f, DamageType::Normal, cfg);
        BattleEventBus::Instance().EmitSfx("snd_coffee_cup_attack", 0.65f);
    }

private:
    bool waterTea_ = false;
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
        CardBase::OnStep(world);
        if (!alive) {
            return;
        }
        if (state == CardState::Sleep && shape < 1) {
            spriteName = "spr_coffee_pot_sleep";
        } else {
            spriteName = ShapeSprite("spr_coffee_pot", shape, 2);
        }
    }

    void OnAttack(BattleWorld& world) override {
        const int cols = world.GetCols();
        const int maxCol = (shape >= 2) ? (cols + 1) : (gridCol + 4);
        bool hasEnemy = false;
        for (const auto& up : world.GetEnemies()) {
            EnemyBase* e = up.get();
            if (!e || !e->alive || e->hp <= 0.0f || e->gridRow != gridRow) {
                continue;
            }
            if (e->feature == TargetFeature::Air) {
                continue;
            }
            const GridCoord ec = world.WorldToGrid(e->x, e->y);
            if (ec.col >= gridCol && ec.col <= maxCol) {
                hasEnemy = true;
                break;
            }
        }
        if (!hasEnemy) {
            return;
        }
        PendingBulletConfig cfg{};
        cfg.shape = shape;
        SpawnConfiguredBullet(world, "coffeepot", x + 50.0f, y - 20.0f, gridRow,
                              atk > 0.0f ? atk : 10.0f, DamageType::Pierce, cfg);
        BattleEventBus::Instance().EmitSfx("snd_coffee_pot_attack", 0.65f);
    }
};

class SaladPultCard : public CardBase {
public:
    void OnCreate(BattleWorld& world) override {
        CardBase::OnCreate(world);
        spriteName = ShapeSprite("spr_salad_pult", shape, 2);
    }

    void OnAttack(BattleWorld& world) override {
        if (world.FindNearestEnemyInRow(gridRow, x - 20.0f,
                                        10.0f * kGridCellSizeX, false) == nullptr) {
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
        SpawnConfiguredBullet(world, "saladpult", x + 40.0f, y - 14.0f, gridRow,
                              atk > 0.0f ? atk : 30.0f, DamageType::Lobbed, cfg);
    }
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
        CardBase::OnStep(world);
    }

    void OnAttack(BattleWorld& world) override {
        if (world.FindNearestEnemyInRow(gridRow, x - 20.0f,
                                        10.0f * kGridCellSizeX, false) == nullptr) {
            return;
        }
        const int shots = (shape >= 2) ? 2 : 1;
        for (int i = 0; i < shots; ++i) {
            const bool poison = (cooldownTimer_ >= cooldown_);
            if (poison) {
                cooldownTimer_ = 0;
            }
            PendingBulletConfig cfg{};
            cfg.shape = shape;
            cfg.poison = poison;
            SpawnConfiguredBullet(world, "stinky_tofu", x + 20.0f, y - 14.0f, gridRow,
                                  atk > 0.0f ? atk : 25.0f, DamageType::Lobbed, cfg);
        }
        BattleEventBus::Instance().EmitSfx("snd_throw", 0.65f);
    }

private:
    int cooldown_ = 480;
    int cooldownTimer_ = 480;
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
            ShapeSprite("spr_mouse_clip_explode", shape, 2), x, y, 1.8f, 26);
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
        frozenTimer = 0;
        triggered_ = false;
        squashTimer_ = 0;
        targetX_ = x;
    }

    void OnStep(BattleWorld& world) override {
        invincible = true;
        iceTimer = 0;
        frozenTimer = 0;
        if (world.IsPaused()) {
            return;
        }
        CardBase::OnStep(world);
        if (!alive) {
            return;
        }
        invincible = true;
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
        const float maxDist = static_cast<float>(cells) * kGridCellSizeX + 1.0f;
        EnemyBase* best = nullptr;
        float bestDist = 1000000.0f;
        for (const auto& up : world.GetEnemies()) {
            EnemyBase* e = up.get();
            if (!e || !e->alive || e->hp <= 0.0f || e->gridRow != gridRow) {
                continue;
            }
            if (e->feature == TargetFeature::Air) {
                continue;
            }
            const float dx = std::fabs(e->x - x);
            if (dx <= maxDist && dx < bestDist) {
                bestDist = dx;
                best = e;
            }
        }
        if (best == nullptr) {
            return;
        }
        triggered_ = true;
        invincible = true;
        const float clamped = std::clamp(best->x - x, -kGridCellSizeX, kGridCellSizeX);
        targetX_ = x + clamped;
        squashTimer_ = 20;
        BattleEventBus::Instance().EmitSfx("snd_flour_sack_find", 0.8f);
    }

private:
    void Impact(BattleWorld& world) {
        const float radius = (shape <= 0) ? 120.0f
                                           : ((shape == 1) ? 200.0f : 400.0f);
        const float r2 = radius * radius;
        const float dmg = atk > 0.0f ? atk : 900.0f;
        for (const auto& up : world.GetEnemies()) {
            EnemyBase* e = up.get();
            if (!e || !e->alive || e->hp <= 0.0f || e->gridRow != gridRow) {
                continue;
            }
            if (e->feature == TargetFeature::Air) {
                continue;
            }
            const float dx = e->x - targetX_;
            const float dy = e->y - y;
            if (dx * dx + dy * dy < r2) {
                e->OnTakeDamage(world, dmg, DamageType::Ash);
            }
        }
        BattleEventBus::Instance().EmitSfx("snd_flour_sack", 0.9f);
        BattleEventBus::Instance().EmitVfx(
            "spr_coke_bomb_explode", targetX_, y, 1.2f, 20);
        alive = false;
    }

    bool triggered_ = false;
    int squashTimer_ = 0;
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
            const float tickDmg = std::max(1.0f, std::round(atk / 120.0f));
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
            ShapeSprite("spr_coke_bomb_explode", shape, 2), x, y, 2.0f, 30);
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
        if (state == CardState::Sleep) {
            invincible = false;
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
        int freeze = (cycle > 0) ? cycle : ((originCycle > 0) ? originCycle : 240);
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
            if (inBlast) {
                blastTargets.push_back(e);
            } else {
                // Full-screen freeze + damage; shape-2 in-blast targets are settled
                // once by the additional bomb blast below (no double damage).
                e->OnTakeDamage(world, dmg, DamageType::TrueDamage);
            }
            if (e->hp > 0.0f) {
                e->frozenTimer = std::max(e->frozenTimer, freeze);
                e->isFrozen = true;
                e->iceTimer = std::max(e->iceTimer, slowFrames);
                e->isSlowdown = true;
                if (inBlast) {
                    e->iceTimer += 1500;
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
            ShapeSprite("spr_ice_bucket_bomb_explode", shape, 2), x, y, 2.0f, 28);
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
            spriteName = ShapeSprite("spr_kettle_bomb_sleep", shape, 1);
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
        if (state == CardState::Sleep) {
            invincible = false;
            spriteName = ShapeSprite("spr_kettle_bomb_sleep", shape, 1);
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
            if (shape >= 2 && stillAlive) {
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
            ShapeSprite("spr_kettle_bomb_explode", shape, 2), x, y, 2.1f, 30);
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
        CardBase::OnStep(world);
        if (!alive) {
            return;
        }
        if (isFrozen || isMedusaStatue || state == CardState::Sleep) {
            return;
        }
        for (const auto& up : world.GetEnemies()) {
            EnemyBase* e = up.get();
            if (!e || !e->alive || e->hp <= 0.0f) {
                continue;
            }
            if (e->gridRow != gridRow) {
                continue;
            }
            if (std::fabs(e->x - x) > 80.0f) {
                continue;
            }
            if (!IsVehicleEnemyId(e->enemyId)) {
                continue;
            }
            e->OnTakeDamage(world, 900.0f, DamageType::TrueDamage);
            BattleEventBus::Instance().EmitSfx("snd_hit2", 0.6f);
            // Self-destruct keeps hp > 0 so CleanupDeadEntities does not count a loss.
            alive = false;
            return;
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
            if (e->feature == TargetFeature::Air) {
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
