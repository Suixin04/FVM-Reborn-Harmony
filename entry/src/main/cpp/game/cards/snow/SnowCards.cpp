#include "game/cards/snow/SnowCards.h"

#include "game/core/BattleEventBus.h"
#include "game/core/BattleWorld.h"
#include "game/core/BehaviorRegistry.h"
#include "game/systems/SpriteAnimSystem.h"

#include <algorithm>
#include <cmath>
#include <string>

// Chapter 9 Snow Mountain cards & bullets:
//   - sea_salt (Floating invincible support bomb -> freeze/petrify cleanse + sea salt shield)
//   - ice_cream_pult + obj_icecreampult_bullet (lobbed freeze pult with large splash scoop)
// Ported 1:1 from FVM-Reborn obj_sea_salt / obj_ice_cream_pult / obj_icecreampult_bullet.
// Strictly -std=c++17 -fno-exceptions -Wall -Wextra clean.

namespace fvm {

namespace {

constexpr float kPi = 3.14159265358979323846f;
constexpr float kDegToRad = kPi / 180.0f;
constexpr float kSeaSaltFlashSpeed = 5.0f;
constexpr int kIceCreamLargeCooldown = 480;
constexpr int kIceCreamAttackAnim = 7;
constexpr int kIceCreamFlashSpeed = 5;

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

bool IsThrowTargetable(const BattleWorld& world, const EnemyBase& e) {
    // Lobbed pult targeting (upstream "throw"/"lob" target class): land, surface water, and submerged diver are valid.
    if (e.feature == TargetFeature::Air ||
        e.feature == TargetFeature::Underground ||
        e.state == EnemyState::Dig) {
        return false;
    }
    if (IsStealthedGhost(world, e)) {
        return false;
    }
    return e.feature == TargetFeature::Land ||
           e.feature == TargetFeature::Water ||
           e.feature == TargetFeature::Underwater;
}

std::string ShapeSprite(const char* base, int shape) {
    if (shape >= 2) return std::string(base) + "_2";
    if (shape == 1) return std::string(base) + "_1";
    return std::string(base);
}

// ==================== sea_salt ====================

class SeaSaltCard final : public CardBase {
public:
    void OnCreate(BattleWorld& world) override {
        CardBase::OnCreate(world);
        invincible = true;
        shapeFeature = "normal";
        spriteName = ShapeSprite("spr_sea_salt", shape);
        idleAnim_ = (shape >= 2) ? 9 : 8;
        animFrame_ = 0;
        animTimer_ = 0;
    }

    void OnStep(BattleWorld& world) override {
        if (world.IsPaused() || !alive) {
            return;
        }
        if (hp <= 0.0f) {
            alive = false;
            return;
        }
        if (flashValue > 0.0f) {
            flashValue = std::max(0.0f, flashValue - 10.0f);
        }
        // Upstream obj_sea_salt/Step_0.gml: every 5 frames advance image_index,
        // then detonate on the cycle after reaching idle_anim (8 / 9).
        if (animTimer_ < static_cast<int>(kSeaSaltFlashSpeed) - 1) {
            ++animTimer_;
        } else {
            if (animFrame_ < idleAnim_) {
                ++animFrame_;
            } else {
                Explode(world);
                alive = false;
                return;
            }
            animTimer_ = 0;
        }
    }

private:
    void Explode(BattleWorld& world) {
        constexpr int kFreezeRange = 2; // 5x5 all shapes
        const int slowRange = (shape >= 2) ? 2 : 1; // 3x3 for 0/1, 5x5 for 2转
        const int shieldFrames = std::max(0, cycle);

        for (const auto& up : world.GetCards()) {
            CardBase* c = up.get();
            if (!c || !c->alive || c->hp <= 0.0f) {
                continue;
            }
            if (c->id == id || c->cardId == "player") {
                continue;
            }
            const int rowGap = std::abs(c->gridRow - gridRow);
            const int colGap = std::abs(c->gridCol - gridCol);
            if (rowGap <= kFreezeRange && colGap <= kFreezeRange) {
                c->frozenTimer = 0;
                c->isFrozen = false;
                if (c->isMedusaStatue || c->medusaStatueTimer > 0) {
                    c->isMedusaStatue = false;
                    c->medusaStatueTimer = 0;
                }
            }
            if (rowGap <= slowRange && colGap <= slowRange) {
                c->iceTimer = 0;
                c->isSlowdown = false;
                GrantSeaSaltShield(c->id, shieldFrames);
            }
        }

        const std::string fx = ShapeSprite("spr_sea_salt_explode", shape);
        BattleEventBus::Instance().EmitVfx(fx, x, y, 1.8f, 30);
    }

    int idleAnim_ = 8;
    int animFrame_ = 0;
    int animTimer_ = 0;
};

// ==================== ice_cream_pult bullet ====================

struct PendingIceCreamBullet {
    bool active = false;
    int shape = 0;
    bool isLarge = false;
    float originalDamage = 0.0f;
    float horizSpeed = 8.0f;
    float cvSpeed = 6.0f;
    float gravity = 0.2f;
    float throwerY = 0.0f;
    EntityId targetEnemyId = kInvalidEntityId;
    bool hasTarget = false;
};

PendingIceCreamBullet g_pendingIceCreamBullet{};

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

class IceCreamPultBullet final : public BulletBase {
public:
    void OnCreate(BattleWorld& /*world*/) override {
        damageType = DamageType::Lobbed;
        targetType = TargetFeature::Land;
        usesAtkBonus = true;
        collidesEnemy = false;
        collidesObstacle = false;
        collidesBrazier = false;
        collidesBounce = false;

        if (g_pendingIceCreamBullet.active) {
            shape_ = g_pendingIceCreamBullet.shape;
            isLarge_ = g_pendingIceCreamBullet.isLarge;
            originalDamage_ = g_pendingIceCreamBullet.originalDamage;
            horizSpeed_ = g_pendingIceCreamBullet.horizSpeed;
            cvSpeed_ = g_pendingIceCreamBullet.cvSpeed;
            gravity_ = g_pendingIceCreamBullet.gravity;
            throwerY_ = g_pendingIceCreamBullet.throwerY;
            targetEnemyId_ = g_pendingIceCreamBullet.targetEnemyId;
            hasTarget_ = g_pendingIceCreamBullet.hasTarget;
        } else {
            shape_ = 0;
            isLarge_ = false;
            originalDamage_ = damage;
            horizSpeed_ = 8.0f;
            cvSpeed_ = 6.0f;
            gravity_ = 0.2f;
            throwerY_ = y + 125.0f;
            hasTarget_ = false;
        }
        moveSpeed = horizSpeed_;
        vx = 0.0f;
        vy = 0.0f;
        depth = -500.0f;
        if (isLarge_) {
            spriteName = ShapeSprite("spr_ice_cream_pult_bullet_large", shape_);
        } else {
            spriteName = ShapeSprite("spr_ice_cream_pult_bullet", shape_);
        }
        SpriteAnimSystem::SetBulletVisualTransform(id, -45.0f * kDegToRad, 1.0f, 1.0f);
    }

    void OnStep(BattleWorld& world) override {
        if (world.IsPaused() || !alive) {
            return;
        }
        ++timer;
        // Upstream obj_icecreampult_bullet: image_angle = 45; image_angle -= 2 per tick.
        const float gmlAngle = 45.0f - 2.0f * static_cast<float>(timer);
        SpriteAnimSystem::SetBulletVisualTransform(id, -gmlAngle * kDegToRad, 1.0f, 1.0f);

        // Parabolic flight: x += move_speed; y -= cvspeed; cvspeed -= cgravity.
        x += horizSpeed_;
        y -= cvSpeed_;
        cvSpeed_ -= gravity_;

        ApplyFruitTartBonus(world, *this);

        // Target died mid-flight: land when bullet has dropped down to thrower Y.
        if (hasTarget_) {
            EnemyBase* t = world.FindEnemy(targetEnemyId_);
            if (t == nullptr || !t->alive || t->hp <= 0.0f) {
                hasTarget_ = false;
                targetGone_ = true;
            }
        }
        if (targetGone_ && y >= throwerY_) {
            Impact(world, nullptr, x, row);
            alive = false;
            return;
        }

        if (x > 2200.0f || y > 1200.0f || x < -200.0f || y < -200.0f) {
            alive = false;
            return;
        }

        EnemyBase* hit = nullptr;
        for (const auto& up : world.GetEnemies()) {
            EnemyBase* e = up.get();
            if (!e || !e->alive || e->hp <= 0.0f) {
                continue;
            }
            if (e->gridRow != row || !IsThrowTargetable(world, *e)) {
                continue;
            }
            if (std::fabs(x - e->x) <= 48.0f) {
                if (hit == nullptr || e->x < hit->x) {
                    hit = e;
                }
            }
        }
        if (hit != nullptr) {
            hittedEnemyId_ = hit->id;
            if (isLarge_) {
                BattleEventBus::Instance().EmitVfx(
                    "spr_iceeggboilerpult_bullet_effect", hit->x, hit->y, 1.8f, 24);
            }
            hit->OnTakeDamage(world, damage, DamageType::Lobbed);
            BattleEventBus::Instance().EmitSfx("snd_hit1", 0.55f);
            if (isLarge_) {
                Impact(world, hit, hit->x, hit->gridRow);
            }
            alive = false;
        }
    }

private:
    void Impact(BattleWorld& world, EnemyBase* hitted, float impactX, int impactRow) {
        if (!isLarge_) {
            return;
        }
        const float splashHalf = 1.5f * kGridCellSizeX;
        const float freezeHalf = (shape_ >= 1) ? 200.0f : 1.5f * kGridCellSizeX;
        const int freezeRowTol = (shape_ >= 1) ? 1 : 0;
        const int freezeFrames = (shape_ >= 2) ? 180 : 120;
        constexpr int kSlowFrames = 240;
        const EntityId hittedId = (hitted != nullptr) ? hitted->id : hittedEnemyId_;

        for (const auto& up : world.GetEnemies()) {
            EnemyBase* e = up.get();
            if (!e || !e->alive || e->hp <= 0.0f) {
                continue;
            }
            if (!IsThrowTargetable(world, *e)) {
                continue;
            }
            // 100% original atk splash in the same row, excluding direct target.
            if (e->id != hittedId &&
                std::fabs(e->x - impactX) < splashHalf &&
                std::abs(e->gridRow - impactRow) <= 0) {
                e->OnTakeDamage(world, originalDamage_, DamageType::Lobbed);
            }
            // Freeze + chill includes the direct target and splash targets (skipping control-immune units).
            if (e->alive && e->hp > 0.0f &&
                std::fabs(e->x - impactX) < freezeHalf &&
                std::abs(e->gridRow - impactRow) <= freezeRowTol) {
                if (!IsFreezeStunImmuneEnemy(*e)) {
                    e->frozenTimer = std::max(e->frozenTimer, freezeFrames);
                    e->isFrozen = true;
                }
                if (!IsSlowdownImmuneEnemy(*e)) {
                    e->iceTimer = std::max(e->iceTimer, kSlowFrames);
                    e->isSlowdown = true;
                }
            }
        }
    }

    int shape_ = 0;
    bool isLarge_ = false;
    float originalDamage_ = 0.0f;
    float horizSpeed_ = 8.0f;
    float cvSpeed_ = 6.0f;
    float gravity_ = 0.2f;
    float throwerY_ = 0.0f;
    EntityId targetEnemyId_ = kInvalidEntityId;
    bool hasTarget_ = false;
    bool targetGone_ = false;
    EntityId hittedEnemyId_ = kInvalidEntityId;
};

// ==================== ice_cream_pult ====================

class IceCreamPultCard final : public CardBase {
public:
    void OnCreate(BattleWorld& world) override {
        CardBase::OnCreate(world);
        spriteName = ShapeSprite("spr_ice_cream_pult", shape);
        iceTimer = 0;
        frozenTimer = 0;
        isSlowdown = false;
        isFrozen = false;
        largeBulletTimer_ = kIceCreamLargeCooldown;
        attackTimer = 0;
    }

    void OnStep(BattleWorld& world) override {
        // Step_2.gml: card is permanently immune to freeze & slowdown.
        iceTimer = 0;
        frozenTimer = 0;
        isSlowdown = false;
        isFrozen = false;
        if (world.IsPaused()) {
            return;
        }
        if (largeBulletTimer_ < kIceCreamLargeCooldown) {
            ++largeBulletTimer_;
        }
        const int savedOriginCycle = originCycle;
        const int savedCycle = cycle;
        const int savedAttackTimer = attackTimer;
        const CardState savedState = state;
        originCycle = 0;
        cycle = 0;
        CardBase::OnStep(world);
        originCycle = savedOriginCycle;
        cycle = (savedOriginCycle > 0) ? savedOriginCycle : savedCycle;
        attackTimer = savedAttackTimer;
        iceTimer = 0;
        frozenTimer = 0;
        isSlowdown = false;
        isFrozen = false;
        if (!alive || hp <= 0.0f) {
            return;
        }
        if (state != CardState::Sleep && state != CardState::Awake &&
            savedState != CardState::Sleep && savedState != CardState::Awake) {
            state = savedState;
        }
        if (state == CardState::Sleep || state == CardState::Awake || isMedusaStatue) {
            attackTimer = 0;
            firedInCycle_ = false;
            return;
        }

        EnemyBase* target = FindTarget(world);
        if (target == nullptr) {
            attackTimer = 0;
            firedInCycle_ = false;
            state = CardState::Idle;
            return;
        }
        const int windup = kIceCreamAttackAnim * kIceCreamFlashSpeed;
        const int effCycle = std::max(windup + 1, cycle);
        if (attackTimer < effCycle - windup) {
            ++attackTimer;
            firedInCycle_ = false;
            state = CardState::Idle;
        } else if (attackTimer < effCycle) {
            if (state != CardState::Attack) {
                state = CardState::Attack;
                SpriteAnimSystem::NotifyCardAttack(
                    id, (largeBulletTimer_ >= kIceCreamLargeCooldown) ? 1 : 0);
            }
            ++attackTimer;
            if (!firedInCycle_ && attackTimer >= effCycle - 10) {
                firedInCycle_ = true;
                Fire(world, *target);
            }
        } else {
            if (!firedInCycle_) {
                Fire(world, *target);
            }
            attackTimer = 0;
            firedInCycle_ = false;
            state = CardState::Idle;
        }
    }

private:
    EnemyBase* FindTarget(BattleWorld& world) const {
        EnemyBase* best = nullptr;
        int minDistance = 100000;
        const int maxCol = world.GetCols() + 1;
        for (const auto& up : world.GetEnemies()) {
            EnemyBase* e = up.get();
            if (!e || !e->alive || e->hp <= 0.0f) {
                continue;
            }
            if (e->gridRow != gridRow) {
                continue;
            }
            if (e->gridCol < gridCol || e->gridCol > maxCol) {
                continue;
            }
            if (!IsThrowTargetable(world, *e)) {
                continue;
            }
            const int dist = e->gridCol - gridCol;
            if (dist < minDistance) {
                minDistance = dist;
                best = e;
            }
        }
        return best;
    }

    void Fire(BattleWorld& world, EnemyBase& target) {
        const float baseAtk = (atk > 0.0f) ? atk : 20.0f;
        const bool isLarge = largeBulletTimer_ >= kIceCreamLargeCooldown;
        const float bx = x + 20.0f;
        // Upstream obj_ice_cream_pult/Other_11.gml: (x + 20, drawY - 125); drawY = y + 22 -> y - 103.
        const float by = y - 103.0f;

        const float distanceX = target.x - bx;
        const float flightTime =
            std::clamp(30.0f + (distanceX / 1000.0f) * 45.0f, 30.0f, 75.0f);
        const float predictedX =
            std::max(x, target.x - target.moveSpeed * flightTime);
        const float totalDistanceX = predictedX - bx;
        const float totalDistanceY = 600.0f;
        const float horizSpeed = totalDistanceX / flightTime;
        const float gravity = (2.0f * totalDistanceY) / (flightTime * flightTime);
        const float cvSpeed = totalDistanceY / flightTime;

        g_pendingIceCreamBullet = PendingIceCreamBullet{};
        g_pendingIceCreamBullet.active = true;
        g_pendingIceCreamBullet.shape = shape;
        g_pendingIceCreamBullet.isLarge = isLarge;
        g_pendingIceCreamBullet.originalDamage = baseAtk;
        g_pendingIceCreamBullet.horizSpeed = horizSpeed;
        g_pendingIceCreamBullet.cvSpeed = cvSpeed;
        g_pendingIceCreamBullet.gravity = gravity;
        g_pendingIceCreamBullet.throwerY = y + 22.0f;
        g_pendingIceCreamBullet.targetEnemyId = target.id;
        g_pendingIceCreamBullet.hasTarget = true;

        const float dmg = isLarge ? baseAtk * 2.0f : baseAtk;
        world.SpawnBullet("obj_icecreampult_bullet", bx, by, gridRow, dmg, DamageType::Lobbed);
        g_pendingIceCreamBullet.active = false;

        if (isLarge) {
            largeBulletTimer_ = 0;
        }
        BattleEventBus::Instance().EmitSfx("snd_throw", 0.65f);
    }

    int largeBulletTimer_ = kIceCreamLargeCooldown;
    bool firedInCycle_ = false;
};

} // namespace

// Static registrations (bullets + cards).
FVM_REGISTER_BULLET("obj_icecreampult_bullet", IceCreamPultBullet);
FVM_REGISTER_BULLET("icecreampult_bullet", IceCreamPultBullet);
FVM_REGISTER_CARD("sea_salt", SeaSaltCard);
FVM_REGISTER_CARD("ice_cream_pult", IceCreamPultCard);

void RegisterSnowCardsAndBullets() {
    auto& reg = BehaviorRegistry::Instance();
    reg.RegisterBullet("obj_icecreampult_bullet",
                       []() { return std::make_unique<IceCreamPultBullet>(); });
    reg.RegisterBullet("icecreampult_bullet",
                       []() { return std::make_unique<IceCreamPultBullet>(); });
    reg.RegisterCard("sea_salt", []() { return std::make_unique<SeaSaltCard>(); });
    reg.RegisterCard("ice_cream_pult", []() { return std::make_unique<IceCreamPultCard>(); });
}

} // namespace fvm
