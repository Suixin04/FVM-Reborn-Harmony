#include "game/enemies/snow/SnowEnemies.h"

#include "game/core/BattleEventBus.h"
#include "game/core/BattleWorld.h"
#include "game/core/BehaviorRegistry.h"
#include "game/systems/SpriteAnimSystem.h"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <memory>
#include <string>
#include <unordered_map>
#include <unordered_set>
#include <utility>
#include <vector>

// Chapter 9 Snow Mountain enemies, 3 BOSSes & sub-entities.
// Ported 1:1 from FVM-Reborn obj_snow_* / obj_skiing_mouse / obj_ice_cart_mouse /
// obj_snowball_mouse / obj_seal_mouse / obj_olaf_mouse / obj_ice_giant_mouse* /
// obj_elsa_mouse* scripts.
// Strictly -std=c++17 -fno-exceptions -Wall -Wextra clean.

namespace fvm {

namespace {

constexpr float kPi = 3.14159265358979323846f;

int ClampI(int v, int lo, int hi) {
    if (hi < lo) return lo;
    return v < lo ? lo : (v > hi ? hi : v);
}

bool IsCoffeeCard(const CardBase& c) {
    return c.layer == CardLayer::Floating || c.shapeFeature == "coffee";
}

bool IsLilypadCard(const CardBase& c) {
    return c.layer == CardLayer::Base || c.shapeFeature == "lilypad" ||
           c.cardId == "wooden_plate" || c.cardId == "lily_pad" ||
           c.cardId == "lotus_plate";
}

bool IsProtectedBossCard(const CardBase& c, bool protectLilypad, bool protectSoda,
                         bool protectDesertWind = false) {
    if (!c.alive || c.hp <= 0.0f) return true;
    if (c.invincible || c.cardId == "player" || c.cardId == "cotton_candy" ||
        IsCoffeeCard(c)) {
        return true;
    }
    if (protectLilypad && IsLilypadCard(c)) return true;
    if (protectSoda && c.cardId == "soda_bubble") return true;
    if (protectDesertWind && c.cardId == "parsnip_salad") return true;
    return false;
}

// Destroys all non-protected cards in (col,row), mirroring boss `instance_destroy`.
int DestroyCardsInCell(BattleWorld& world, int col, int row, bool protectLilypad,
                       bool protectSoda, bool protectDesertWind = false) {
    if (!world.IsInsideGrid(col, row)) return 0;
    std::vector<EntityId> victims;
    for (const auto& up : world.GetCards()) {
        CardBase* c = up.get();
        if (!c || !c->alive || c->hp <= 0.0f) continue;
        if (c->gridCol != col || c->gridRow != row) continue;
        if (IsProtectedBossCard(*c, protectLilypad, protectSoda, protectDesertWind)) {
            continue;
        }
        victims.push_back(c->id);
    }
    int destroyed = 0;
    for (EntityId cid : victims) {
        if (CardBase* c = world.FindCard(cid)) {
            if (!c->alive || c->hp <= 0.0f) continue;
            c->hp = 0.0f;
            c->alive = false;
            ++destroyed;
        }
    }
    return destroyed;
}

void TickBasicStatuses(EnemyBase& e) {
    if (e.iceTimer > 0) {
        --e.iceTimer;
        e.isSlowdown = true;
    } else {
        e.isSlowdown = false;
    }
    if (e.frozenTimer > 0) {
        --e.frozenTimer;
        e.isFrozen = true;
    } else {
        e.isFrozen = false;
    }
    if (e.scareTimer > 0) {
        --e.scareTimer;
        e.isScare = true;
    } else {
        e.isScare = false;
    }
    if (e.stunTimer > 0) {
        --e.stunTimer;
        e.isStun = true;
    } else {
        e.isStun = false;
    }
    if (e.flashValue > 0.0f) {
        e.flashValue = std::max(0.0f, e.flashValue - 10.0f);
    }
}

void ClearBossControlStatuses(EnemyBase& e) {
    e.frozenTimer = 0;
    e.isFrozen = false;
    e.stunTimer = 0;
    e.isStun = false;
    e.scareTimer = 0;
    e.isScare = false;
    if (e.iceTimer > 0) {
        --e.iceTimer;
    }
    e.isSlowdown = false;
    if (e.flashValue > 0.0f) {
        e.flashValue = std::max(0.0f, e.flashValue - 10.0f);
    }
}

CardBase* FindMeleeTarget(BattleWorld& world, int row, float fromX, float range,
                          bool giant) {
    CardBase* best = nullptr;
    for (const auto& up : world.GetCards()) {
        CardBase* c = up.get();
        if (!c || !c->alive || c->hp <= 0.0f) continue;
        if (c->gridRow != row) continue;
        if (c->layer == CardLayer::Floating) continue;
        if (!giant && c->shapeFeature == "dwarf") continue;
        const float dx = fromX - c->x;
        if (dx > 0.0f && dx <= range) {
            if (best == nullptr || c->x > best->x ||
                (c->x == best->x && c->layer > best->layer)) {
                best = c;
            }
        }
    }
    return best;
}

CardBase* FindRightwardTarget(BattleWorld& world, int row, float fromX, float range,
                              bool giant) {
    CardBase* best = nullptr;
    for (const auto& up : world.GetCards()) {
        CardBase* c = up.get();
        if (!c || !c->alive || c->hp <= 0.0f) continue;
        if (c->gridRow != row) continue;
        if (c->layer == CardLayer::Floating) continue;
        if (!giant && c->shapeFeature == "dwarf") continue;
        const float dx = c->x - fromX;
        if (dx > 0.0f && dx <= range) {
            if (best == nullptr || c->x < best->x ||
                (c->x == best->x && c->layer > best->layer)) {
                best = c;
            }
        }
    }
    return best;
}

bool CellHasBlockCard(BattleWorld& world, int col, int row) {
    const GridCell* cell = world.GetCell(col, row);
    if (cell == nullptr) return false;
    for (int l = 0; l < 4; ++l) {
        const EntityId id = cell->cardLayers[static_cast<size_t>(l)];
        if (id == kInvalidEntityId) continue;
        CardBase* c = world.FindCard(id);
        if (!c || !c->alive || c->hp <= 0.0f) continue;
        if (c->cardId == "chocolate_bread" || c->cardId == "pineapple_explosive_bread") {
            return true;
        }
    }
    return false;
}

EnemyBase* SpawnSubEnemy(BattleWorld& world, const std::string& id, int row, float x,
                         float y) {
    const int rows = std::max(1, world.GetRows());
    const int safeRow = ClampI(row, 0, rows - 1);
    const EntityId eid = world.SpawnEnemy(id, safeRow, x);
    EnemyBase* e = world.FindEnemy(eid);
    if (e != nullptr) {
        e->x = x;
        e->y = y;
        const GridCoord gc = world.WorldToGrid(x, y);
        if (gc.valid) {
            e->gridCol = gc.col;
            e->gridRow = gc.row;
        }
    }
    return e;
}

struct PendingSnowSpawn {
    int kind = 0; // 1 = balloon bullet, 2 = snow devil, 3 = elsa skill3 tornado
    int targetCol = -1;
    int targetRow = -1;
    float spawnY = 0.0f;
    float colF = 7.0f;
    float rowF = 0.0f;
    float xSpeed = -1.0f;
    float ySpeed = 0.0f;
    bool enhanced = false;
    float elsaTargetRow = 3.0f;
    int elsaMoveDir = -1;
};

PendingSnowSpawn g_pendingSnowSpawn{};

// ============================================================================
// 1. snow_normal_mouse
// ============================================================================
class SnowNormalMouse final : public EnemyBase {
public:
    SnowNormalMouse() {
        enemyId = "snow_normal_mouse";
        hp = 300.0f;
        maxHp = 300.0f;
    }

    void OnCreate(BattleWorld& world) override {
        EnemyBase::OnCreate(world);
        enemyId = "snow_normal_mouse";
        moveSpeed = 0.32f;
        atk = 10.0f;
        atkCycle = 36;
        attackRange = 90.0f;
        hurtRate = 0.5f;
        ashProof = false;
        specialAsh = false;
        feature = TargetFeature::Land;
        canUseLadder = true;
        spriteName = "spr_snow_normal_mouse";
    }

    void OnStep(BattleWorld& world) override {
        EnemyBase::OnStep(world);
    }
};

// ============================================================================
// 2. snow_football_fan_mouse (total 1400 HP, helmet 1100 threshold)
// ============================================================================
class SnowFootballFanMouse final : public EnemyBase {
public:
    SnowFootballFanMouse() {
        enemyId = "snow_football_fan_mouse";
        hp = 1400.0f;
        maxHp = 1400.0f;
        helmetHp = 1100.0f;
        helmetMaxHp = 1100.0f;
    }

    void OnCreate(BattleWorld& world) override {
        EnemyBase::OnCreate(world);
        enemyId = "snow_football_fan_mouse";
        moveSpeed = 0.30f;
        atk = 10.0f;
        atkCycle = 36;
        attackRange = 90.0f;
        ashProof = false;
        specialAsh = false;
        feature = TargetFeature::Land;
        canUseLadder = true;
        armorDropped_ = false;
        const float savedHelmet = helmetHp;
        if (savedHelmet <= 0.0f) {
            helmetHp = 1100.0f;
            helmetMaxHp = 1100.0f;
        }
        spriteName = "spr_snow_football_fan_mouse_helmet";
    }

    float OnTakeDamage(BattleWorld& world, float amount, DamageType type) override {
        if (!alive || hp <= 0.0f || amount <= 0.0f) return 0.0f;
        const float savedHelmet = helmetHp;
        helmetHp = 0.0f;
        const float dealt = EnemyBase::OnTakeDamage(world, amount, type);
        helmetHp = savedHelmet;
        if (dealt > 0.0f && !armorDropped_ && hp <= maxHp - helmetHp) {
            DropHelmet();
        }
        return dealt;
    }

    void OnStep(BattleWorld& world) override {
        if (!armorDropped_ && hp <= maxHp - helmetHp) {
            DropHelmet();
        }
        spriteName = armorDropped_ ? "spr_snow_football_fan_mouse"
                                   : "spr_snow_football_fan_mouse_helmet";
        EnemyBase::OnStep(world);
    }

private:
    void DropHelmet() {
        armorDropped_ = true;
        spriteName = "spr_snow_football_fan_mouse";
        SpriteAnimSystem::SpawnArmorDropVisual("spr_football_helmet", 0,
                                               x - 25.0f, y - 135.0f, y - 8.0f,
                                               gridRow, false, false,
                                               3.8f, -6.5f, 0.8f);
        BattleEventBus::Instance().EmitSfx("snd_hit1", 0.7f);
    }

    bool armorDropped_ = false;
};

// ============================================================================
// 3. skiing_mouse (vaults one non-blocking card, drops board -> 0.3 speed)
// ============================================================================
class SkiingMouse final : public EnemyBase {
public:
    SkiingMouse() {
        enemyId = "skiing_mouse";
        hp = 500.0f;
        maxHp = 500.0f;
    }

    void OnCreate(BattleWorld& world) override {
        EnemyBase::OnCreate(world);
        enemyId = "skiing_mouse";
        moveSpeed = 0.9f;
        atk = 10.0f;
        atkCycle = 36;
        attackRange = 90.0f;
        ashProof = false;
        specialAsh = false;
        feature = TargetFeature::Land;
        spriteName = "spr_skiing_mouse_skate";
        skipped_ = false;
        jumpActive_ = false;
        jumpTimer_ = 0;
        state = EnemyState::Normal;
    }

    void OnStep(BattleWorld& world) override {
        if (!alive || world.IsPaused()) return;
        if (skipped_ || hp <= 0.0f) {
            spriteName = "spr_skiing_mouse";
            moveSpeed = 0.3f;
        }
        EnemyBase::OnStep(world);
        if (!alive || hp <= 0.0f) return;
        if (isFrozen || isScare || isStun) return;

        if (!skipped_ && state == EnemyState::Attack) {
            CardBase* target = world.FindCard(targetCardId);
            bool blocked = true;
            if (target != nullptr) {
                blocked = CellHasBlockCard(world, target->gridCol, target->gridRow);
            }
            if (!blocked) {
                state = EnemyState::Acting;
                jumpActive_ = true;
                jumpTimer_ = 0;
                timer = 0;
                attackTimer = 0;
                targetCardId = kInvalidEntityId;
            }
        }

        if (jumpActive_) {
            if (state != EnemyState::Acting) {
                jumpActive_ = false;
            } else {
                ++jumpTimer_;
                x = std::max(kGridOffsetX - 45.0f, x - 1.8f * (isSlowdown ? 0.5f : 1.0f));
                if (jumpTimer_ >= 10 * (isSlowdown ? 12 : 6)) {
                    skipped_ = true;
                    jumpActive_ = false;
                    jumpTimer_ = 0;
                    moveSpeed = 0.3f;
                    attackTimer = 0;
                    timer = 0;
                    state = EnemyState::Normal;
                    spriteName = "spr_skiing_mouse";
                }
            }
        }
        const GridCoord gc = world.WorldToGrid(x, y);
        if (gc.valid) {
            gridCol = gc.col;
            gridRow = gc.row;
        }
    }

private:
    bool skipped_ = false;
    bool jumpActive_ = false;
    int jumpTimer_ = 0;
};

// ============================================================================
// 4a. snow_balloon_mouse
// ============================================================================
class SnowBalloonMouse final : public EnemyBase {
public:
    SnowBalloonMouse() {
        enemyId = "snow_balloon_mouse";
        hp = 1200.0f;
        maxHp = 1200.0f;
        helmetHp = 900.0f;
        helmetMaxHp = 900.0f;
    }

    void OnCreate(BattleWorld& world) override {
        EnemyBase::OnCreate(world);
        enemyId = "snow_balloon_mouse";
        moveSpeed = 0.6f;
        atk = 10.0f;
        atkCycle = 36;
        attackRange = 90.0f;
        ashProof = true;
        specialAsh = true;
        feature = TargetFeature::Air;
        spriteName = "spr_snow_balloon_mouse_air";
        helmetHp = 900.0f;
        helmetMaxHp = 900.0f;
        state = EnemyState::Appear;
        timer = 0;
        animTimer_ = 0;
        thrown_ = false;
        y -= 30.0f;
    }

    float OnTakeDamage(BattleWorld& world, float amount, DamageType type) override {
        if (!alive || hp <= 0.0f || amount <= 0.0f) return 0.0f;
        const float savedHelmet = helmetHp;
        helmetHp = 0.0f;
        const float dealt = EnemyBase::OnTakeDamage(world, amount, type);
        helmetHp = savedHelmet;
        return dealt;
    }

    void OnStep(BattleWorld& world) override {
        if (!alive || world.IsPaused()) return;
        if (state == EnemyState::Normal || state == EnemyState::Attack) {
            EnemyBase::OnStep(world);
            return;
        }
        TickBasicStatuses(*this);
        if (hp <= 0.0f) {
            spriteName = "spr_snow_balloon_mouse_land";
            if (state != EnemyState::Dead) {
                timer = 0;
                state = EnemyState::Dead;
            }
            targetCardId = kInvalidEntityId;
            return;
        }
        if (isFrozen || isScare || isStun) return;

        const GridCoord gc = world.WorldToGrid(x, y);
        gridCol = gc.col;
        gridRow = gc.row;
        const int flashSpeed = isSlowdown ? 12 : 6;
        const float currentMoveSpeed = isSlowdown ? moveSpeed * 0.5f : moveSpeed;

        if (!thrown_ && state == EnemyState::Appear && gridCol <= 6) {
            state = EnemyState::Dig;
            timer = 0;
            animTimer_ = 0;
            spriteName = "spr_snow_balloon_mouse_throw";
        }

        if (state == EnemyState::Appear) {
            ++animTimer_;
            x -= currentMoveSpeed * moveSpeedModify;
            if (hp <= maxHp - helmetHp || x <= kGridOffsetX + 150.0f) {
                state = EnemyState::Acting;
                spriteName = "spr_snow_balloon_mouse_drop";
                animTimer_ = 0;
            }
        }
        if (state == EnemyState::Acting) {
            feature = TargetFeature::Land;
            ++animTimer_;
            y += isSlowdown ? 0.5f : 1.0f;
            if (animTimer_ >= flashSpeed * 9 - 1) {
                state = EnemyState::Normal;
                spriteName = "spr_snow_balloon_mouse_land";
                moveSpeed = 0.3f;
                animTimer_ = 0;
                helmetHp = 0.0f;
                helmetMaxHp = 0.0f;
                targetCardId = kInvalidEntityId;
                attackTimer = 0;
                timer = 0;
            }
        }
        if (state == EnemyState::Dig) {
            ++animTimer_;
            if (animTimer_ == flashSpeed * 5) {
                PendingSnowSpawn cfg{};
                cfg.kind = 1;
                cfg.targetCol = gridCol;
                cfg.targetRow = gridRow;
                cfg.spawnY = y - 100.0f;
                g_pendingSnowSpawn = cfg;
                world.SpawnEnemy("snow_balloon_mouse_bullet", gridRow, x - 20.0f);
                g_pendingSnowSpawn = PendingSnowSpawn{};
            }
            if (animTimer_ >= flashSpeed * 8 - 1) {
                thrown_ = true;
                state = EnemyState::Appear;
                spriteName = "spr_snow_balloon_mouse_act";
                animTimer_ = 0;
            }
        }
        const GridCoord after = world.WorldToGrid(x, y);
        if (after.valid) {
            gridCol = after.col;
            gridRow = after.row;
        }
    }

private:
    int animTimer_ = 0;
    bool thrown_ = false;
};

// ============================================================================
// 4b. snow_balloon_mouse_bullet
// ============================================================================
class SnowBalloonMouseBullet final : public EnemyBase {
public:
    SnowBalloonMouseBullet() {
        enemyId = "snow_balloon_mouse_bullet";
        hp = 1.0f;
        maxHp = 1.0f;
    }

    void OnCreate(BattleWorld& world) override {
        EnemyBase::OnCreate(world);
        enemyId = "snow_balloon_mouse_bullet";
        hp = 1.0f;
        maxHp = 1.0f;
        moveSpeed = 0.0f;
        atk = 0.0f;
        ashProof = true;
        specialAsh = true;
        feature = TargetFeature::Air;
        spriteName = "spr_snow_balloon_mouse_bullet";
        state = EnemyState::Appear;
        timer = 0;
        if (g_pendingSnowSpawn.kind == 1) {
            targetCol_ = g_pendingSnowSpawn.targetCol;
            targetRow_ = g_pendingSnowSpawn.targetRow;
            y = g_pendingSnowSpawn.spawnY;
        } else {
            targetCol_ = gridCol;
            targetRow_ = gridRow;
        }
    }

    float OnTakeDamage(BattleWorld& /*world*/, float /*amount*/, DamageType /*type*/) override {
        return 0.0f;
    }

    void OnStep(BattleWorld& world) override {
        if (!alive || world.IsPaused()) return;
        ++timer;
        y += 5.0f;
        const WorldPos targetPos = world.GridToWorld(targetCol_, targetRow_);
        if (y >= targetPos.y) {
            for (const auto& up : world.GetCards()) {
                CardBase* c = up.get();
                if (!c || !c->alive || c->hp <= 0.0f) continue;
                if (std::abs(c->gridCol - targetCol_) > 1 ||
                    std::abs(c->gridRow - targetRow_) > 1) {
                    continue;
                }
                if (c->cardId == "player" || c->layer == CardLayer::Floating ||
                    c->invincible || c->cardId == "cotton_candy") {
                    continue;
                }
                c->frozenTimer = std::max(c->frozenTimer, 30 * 60);
                c->iceTimer = std::max(c->iceTimer, 60 * 60);
                c->isFrozen = true;
                c->isSlowdown = true;
            }
            BattleEventBus::Instance().EmitVfx("spr_snow_balloon_mouse_bullet_effect",
                                               x, y - 25.0f, 1.8f, 25);
            alive = false;
        }
    }

private:
    int targetCol_ = 0;
    int targetRow_ = 0;
};

// ============================================================================
// 5. ice_cart_mouse + ice_cart_mouse_bullet
// ============================================================================
struct PendingIceCartBullet {
    bool active = false;
    int targetCol = 0;
    float targetX = 0.0f;
    float horizSpeed = -12.0f;
    float cvSpeed = -7.0f;
    float gravity = 0.2f;
};

PendingIceCartBullet g_pendingIceCartBullet{};

CardBase* PickShovelOrderCard(BattleWorld& world, int col, int row) {
    const GridCell* cell = world.GetCell(col, row);
    if (cell == nullptr) return nullptr;
    // shovel_order: normal (Main) -> shield/shield_outer (Overlay) -> lilypad (Base) -> coffee (Floating)
    static constexpr int kLayerOrder[4] = {
        static_cast<int>(CardLayer::Main),
        static_cast<int>(CardLayer::Overlay),
        static_cast<int>(CardLayer::Base),
        static_cast<int>(CardLayer::Floating)};
    for (int pass = 0; pass < 4; ++pass) {
        const EntityId id = cell->cardLayers[static_cast<size_t>(kLayerOrder[pass])];
        if (id == kInvalidEntityId) continue;
        CardBase* c = world.FindCard(id);
        if (c != nullptr && c->alive && c->hp > 0.0f) {
            return c;
        }
    }
    return nullptr;
}

class IceCartBullet final : public BulletBase {
public:
    void OnCreate(BattleWorld& world) override {
        spriteName = "spr_ice_cart_mouse_bullet";
        damageType = DamageType::Normal;
        targetType = TargetFeature::Land;
        collidesEnemy = false;
        collidesObstacle = false;
        collidesBrazier = false;
        collidesBounce = false;
        depth = -200.0f;
        if (g_pendingIceCartBullet.active) {
            targetCol_ = g_pendingIceCartBullet.targetCol;
            targetX_ = g_pendingIceCartBullet.targetX;
            horizSpeed_ = g_pendingIceCartBullet.horizSpeed;
            cvSpeed_ = g_pendingIceCartBullet.cvSpeed;
            gravity_ = g_pendingIceCartBullet.gravity;
        } else {
            const GridCoord gc = world.WorldToGrid(x, y);
            targetCol_ = gc.col;
            targetX_ = world.GridToWorld(gc.col, ClampI(gc.row, 0, std::max(0, world.GetRows() - 1))).x;
            horizSpeed_ = -12.0f;
            cvSpeed_ = -7.0f;
            gravity_ = 0.2f;
        }
        moveSpeed = horizSpeed_;
        vx = 0.0f;
        vy = 0.0f;
        SpriteAnimSystem::SetBulletVisualTransform(id, -60.0f * (kPi / 180.0f), 1.0f, 1.0f);
    }

    void OnStep(BattleWorld& world) override {
        if (!alive || world.IsPaused()) return;
        ++timer;
        if (x > 2200.0f || y > 1200.0f || x < -200.0f || y < -200.0f) {
            alive = false;
            return;
        }
        x += horizSpeed_;
        y -= cvSpeed_;
        cvSpeed_ -= gravity_;
        SpriteAnimSystem::SetBulletVisualTransform(
            id, -(60.0f + 5.0f * static_cast<float>(timer)) * (kPi / 180.0f), 1.0f, 1.0f);
        if (std::fabs(x - targetX_) <= 10.0f) {
            if (CardBase* target = PickShovelOrderCard(world, targetCol_, row)) {
                target->OnDamaged(world, damage);
            }
            BattleEventBus::Instance().EmitVfx("spr_ice_egg_pisces_bullet_effect", x, y,
                                               1.8f, 50);
            alive = false;
        }
    }

private:
    int targetCol_ = 0;
    float targetX_ = 0.0f;
    float horizSpeed_ = -12.0f;
    float cvSpeed_ = -7.0f;
    float gravity_ = 0.2f;
};

class IceCartMouse final : public EnemyBase {
public:
    IceCartMouse() {
        enemyId = "ice_cart_mouse";
        hp = 1250.0f;
        maxHp = 1250.0f;
    }

    void OnCreate(BattleWorld& world) override {
        EnemyBase::OnCreate(world);
        enemyId = "ice_cart_mouse";
        moveSpeed = 0.6f;
        atk = 2000.0f;
        atkCycle = 1;
        attackRange = 90.0f;
        ashProof = false;
        specialAsh = true;
        canUseLadder = false;
        feature = TargetFeature::Land;
        state = EnemyState::Appear;
        spriteName = "spr_ice_cart_mouse_move";
        timer = 0;
        attackTimer = 0;
        animTimer_ = 0;
        targetCol_ = -1;
        bombarding_ = false;
    }

    void OnStep(BattleWorld& world) override {
        if (!alive || world.IsPaused()) return;
        if (hp <= 0.0f) {
            bombarding_ = false;
            spriteName = "spr_ice_cart_mouse";
            EnemyBase::OnStep(world);
            return;
        }

        const GridCoord gc = world.WorldToGrid(x, y);
        gridCol = gc.col;
        gridRow = gc.row;
        const int cols = world.GetCols();

        auto findTargetInCol = [&](int col) -> bool {
            for (const auto& up : world.GetCards()) {
                const CardBase* c = up.get();
                if (!c || !c->alive || c->hp <= 0.0f) continue;
                if (c->gridCol != col || c->gridRow != gridRow) continue;
                if (IsCoffeeCard(*c) || c->shapeFeature == "dwarf") continue;
                return true;
            }
            return false;
        };

        if (state == EnemyState::Appear) {
            TickBasicStatuses(*this);
            if (isFrozen || isStun || isScare) return;
            const float currentMoveSpeed = isSlowdown ? moveSpeed * 0.5f : moveSpeed;
            ++animTimer_;
            x -= currentMoveSpeed;
            if (x <= world.GridToWorld(9, gridRow).x) {
                animTimer_ = 0;
                spriteName = "spr_ice_cart_mouse";
                state = EnemyState::Normal;
            }
            const GridCoord after = world.WorldToGrid(x, y);
            if (after.valid) {
                gridCol = after.col;
                gridRow = after.row;
            }
            return;
        }

        if (!bombarding_) {
            targetCol_ = -1;
            const int targetRange = ClampI(gridCol, 0, std::max(0, cols - 1));
            for (int i = 0; i < targetRange; ++i) {
                if (findTargetInCol(i)) {
                    targetCol_ = i;
                    attackTimer = 0;
                    animTimer_ = 0;
                    bombarding_ = true;
                    state = EnemyState::Idle;
                    spriteName = "spr_ice_cart_mouse";
                    break;
                }
            }
        }

        if (bombarding_) {
            TickBasicStatuses(*this);
            if (isFrozen || isStun || isScare) return;
            const int flashSpeed = isSlowdown ? 12 : 6;
            const int currentCycle = isSlowdown ? 600 : 300;
            bool found = false;
            targetCol_ = -1;
            const int limitCol = ClampI(gridCol, 0, cols);
            for (int i = 0; i < limitCol; ++i) {
                if (findTargetInCol(i)) {
                    targetCol_ = i;
                    found = true;
                    break;
                }
            }
            if (!found) {
                bombarding_ = false;
                state = EnemyState::Normal;
                attackTimer = 0;
                animTimer_ = 0;
            } else {
                spriteName = "spr_ice_cart_mouse";
                ++attackTimer;
                if (attackTimer < currentCycle - flashSpeed * 12) {
                    state = EnemyState::Idle;
                } else {
                    state = EnemyState::Attack;
                }
                if (attackTimer == currentCycle - flashSpeed * 7) {
                    FireIceBall(world);
                }
                if (attackTimer >= currentCycle) {
                    attackTimer = 0;
                    animTimer_ = 0;
                    state = EnemyState::Idle;
                }
                return;
            }
        }

        // No non-coffee/non-dwarf targets ahead in lane: roll forward crushing obstacles!
        if (state == EnemyState::Idle) {
            state = EnemyState::Normal;
        }
        spriteName = "spr_ice_cart_mouse";
        EnemyBase::OnStep(world);
    }

private:
    void FireIceBall(BattleWorld& world) {
        if (targetCol_ < 0) return;
        const float bx = x - 10.0f;
        // Upstream obj_ice_cart_mouse/Step_0.gml:137 spawns at (x - 10, y - 220) where
        // enemy renders at enemyBaseY = y + 34.0f.
        const float by = (y + 34.0f) - 220.0f;
        const float targetX = world.GridToWorld(targetCol_, gridRow).x;
        const float distanceX = targetX - bx;
        const float flightTime =
            std::clamp(75.0f + (distanceX / 1000.0f) * 45.0f, 75.0f, 120.0f);
        const float totalDistanceY = 600.0f;
        const float horizSpeed = distanceX / flightTime;
        const float gravity = (2.0f * totalDistanceY) / (flightTime * flightTime);
        const float cvSpeed =
            (totalDistanceY - 0.05f * gravity * flightTime * flightTime) / flightTime;
        g_pendingIceCartBullet = PendingIceCartBullet{};
        g_pendingIceCartBullet.active = true;
        g_pendingIceCartBullet.targetCol = targetCol_;
        g_pendingIceCartBullet.targetX = targetX;
        g_pendingIceCartBullet.horizSpeed = horizSpeed;
        g_pendingIceCartBullet.cvSpeed = cvSpeed;
        g_pendingIceCartBullet.gravity = gravity;
        world.SpawnBullet("ice_cart_mouse_bullet", bx, by, gridRow, 10.0f, DamageType::Normal);
        g_pendingIceCartBullet.active = false;
    }

    int animTimer_ = 0;
    int targetCol_ = -1;
    bool bombarding_ = false;
};

// ============================================================================
// 6a. snowball_mouse
// ============================================================================
class SnowballMouse final : public EnemyBase {
public:
    SnowballMouse() {
        enemyId = "snowball_mouse";
        hp = 1500.0f;
        maxHp = 1500.0f;
    }

    void OnCreate(BattleWorld& world) override {
        EnemyBase::OnCreate(world);
        enemyId = "snowball_mouse";
        moveSpeed = 0.6f;
        atk = 10.0f;
        atkCycle = 36;
        attackRange = 90.0f;
        ashProof = false;
        specialAsh = false;
        feature = TargetFeature::Land;
        state = EnemyState::Appear;
        spriteName = "spr_snowball_mouse_act";
        timer = 0;
        attackTimer = 0;
        animTimer_ = 0;
        thrown_ = false;
    }

    void OnStep(BattleWorld& world) override {
        if (!alive || world.IsPaused()) return;
        if (state == EnemyState::Normal || state == EnemyState::Attack) {
            EnemyBase::OnStep(world);
            return;
        }
        TickBasicStatuses(*this);
        if (hp <= 0.0f) {
            if (state != EnemyState::Dead) {
                state = EnemyState::Dead;
                timer = 0;
                spriteName = "spr_snowball_mouse";
            }
            return;
        }
        if (isFrozen || isStun || isScare) return;
        if (state == EnemyState::Appear) {
            const float targetX = world.GridToWorld(9, gridRow).x + 10.0f;
            if (x != targetX) x = targetX;
            const int flashSpeed = isSlowdown ? 12 : 6;
            ++animTimer_;
            if (!thrown_ && animTimer_ >= flashSpeed * 4 - 1) {
                thrown_ = true;
                SpawnSubEnemy(world, "snowball_mouse_ball", gridRow, x - 80.0f, y);
            }
            if (animTimer_ >= flashSpeed * 7 - 1) {
                timer = 0;
                attackTimer = 0;
                state = EnemyState::Normal;
                spriteName = "spr_snowball_mouse";
            }
        }
    }

private:
    int animTimer_ = 0;
    bool thrown_ = false;
};

// ============================================================================
// 6b. snowball_mouse_ball (uncontrollable rolling ball, crushes 90px ahead)
// ============================================================================
class SnowballMouseBall final : public EnemyBase {
public:
    SnowballMouseBall() {
        enemyId = "snowball_mouse_ball";
        hp = 1500.0f;
        maxHp = 1500.0f;
        ashProof = true;
        specialAsh = true;
    }

    void OnCreate(BattleWorld& world) override {
        EnemyBase::OnCreate(world);
        enemyId = "snowball_mouse_ball";
        hp = 1500.0f;
        maxHp = 1500.0f;
        moveSpeed = 0.9f;
        atk = 0.0f;
        attackRange = 90.0f;
        ashProof = true;
        specialAsh = true;
        feature = TargetFeature::Land;
        spriteName = "spr_snowball_mouse_ball";
        timer = 0;
        mode_ = 0; // 0=anim 1=idle
        state = EnemyState::Appear;
        drawAlpha = 1.0f;
    }

    void OnStep(BattleWorld& world) override {
        if (!alive || world.IsPaused()) return;
        if (hp <= 0.0f) return;
        // Step_2.gml: immune to all control statuses + ash.
        frozenTimer = 0;
        isFrozen = false;
        stunTimer = 0;
        isStun = false;
        scareTimer = 0;
        isScare = false;
        iceTimer = 0;
        isSlowdown = false;
        if (flashValue > 0.0f) {
            flashValue = std::max(0.0f, flashValue - 10.0f);
        }
        const GridCoord zombieGrid = world.WorldToGrid(x, y);
        const int row = zombieGrid.row;
        ++timer;
        if (mode_ == 0) {
            state = EnemyState::Appear;
            const float stopX = world.GridToWorld(5, row).x;
            if (x > stopX) {
                x -= moveSpeed;
                if (x < stopX) x = stopX;
                if (x <= stopX) {
                    mode_ = 1;
                    timer = 0;
                    state = EnemyState::Idle;
                }
            } else {
                mode_ = 1;
                timer = 0;
                state = EnemyState::Idle;
            }
        } else {
            state = EnemyState::Idle;
        }

        // Crush every non-protected card in the same row within 90px ahead.
        for (const auto& up : world.GetCards()) {
            CardBase* c = up.get();
            if (!c || !c->alive || c->hp <= 0.0f) continue;
            if (c->gridRow != row || c->invincible || c->cardId == "player" ||
                IsCoffeeCard(*c)) {
                continue;
            }
            const float dx = c->x - x;
            if (dx <= 0.0f && dx > -attackRange) {
                c->hp = 0.0f;
                c->alive = false;
            }
        }
        if (zombieGrid.valid) {
            gridCol = zombieGrid.col;
            gridRow = zombieGrid.row;
        }
    }

private:
    int mode_ = 0;
};

// ============================================================================
// 7a. snow_giant_mouse
// ============================================================================
class SnowGiantMouse final : public EnemyBase {
public:
    SnowGiantMouse() {
        enemyId = "snow_giant_mouse";
        hp = 3500.0f;
        maxHp = 3500.0f;
        giantType = true;
        ashProof = true;
    }

    void OnCreate(BattleWorld& world) override {
        EnemyBase::OnCreate(world);
        enemyId = "snow_giant_mouse";
        moveSpeed = 0.27f;
        atk = 900.0f;
        atkCycle = 108;
        attackRange = 120.0f;
        hurtRate = 0.5f;
        giantType = true;
        ashProof = true;
        specialAsh = true;
        feature = TargetFeature::Land;
        spriteName = "spr_snow_giant_mouse";
        attackAnim_ = 19;
        state = EnemyState::Normal;
        targetCardId = kInvalidEntityId;
        graveSpawned_ = false;
    }

    void OnStep(BattleWorld& world) override {
        if (!alive || world.IsPaused()) return;
        TickBasicStatuses(*this);
        if (hp <= 0.0f) {
            state = EnemyState::Dead;
            targetCardId = kInvalidEntityId;
            return;
        }
        if (isFrozen || isScare || isStun) return;
        const GridCoord gc = world.WorldToGrid(x, y);
        gridCol = gc.col;
        gridRow = gc.row;
        const int flashSpeed = isSlowdown ? 12 : 6;
        const float speed = isSlowdown ? moveSpeed * 0.5f : moveSpeed;

        if (state == EnemyState::Normal) {
            ++timer;
            x -= speed * moveSpeedModify;
            CardBase* target = FindMeleeTarget(world, gridRow, x, attackRange, true);
            if (target != nullptr) {
                state = EnemyState::Attack;
                targetCardId = target->id;
                attackTimer = 0;
                timer = 0;
            }
        }
        if (state == EnemyState::Attack) {
            state = EnemyState::Acting;
            timer = 0;
        }
        if (state == EnemyState::Acting) {
            ++timer;
            if (timer == 10 * flashSpeed) {
                CardBase* target = world.FindCard(targetCardId);
                if (target != nullptr && target->alive && target->hp > 0.0f &&
                    !target->invincible) {
                    target->OnDamaged(world, atk > 0.0f ? atk : 900.0f);
                }
            }
            if (timer >= attackAnim_ * flashSpeed - 1) {
                state = EnemyState::Normal;
                targetCardId = kInvalidEntityId;
                timer = 0;
                attackTimer = 0;
            }
        }
        const GridCoord after = world.WorldToGrid(x, y);
        if (after.valid) {
            gridCol = after.col;
            gridRow = after.row;
        }
    }

    void OnDie(BattleWorld& world) override {
        if (graveSpawned_) return;
        graveSpawned_ = true;
        const int col = gridCol;
        const int row = gridRow;
        world.DestroyCardsInCellByEnemy(col, row, true);
        const WorldPos p = world.GridToWorld(col, row);
        SpawnSubEnemy(world, "snow_giant_mouse_grave", row, p.x, p.y);
    }

private:
    int attackAnim_ = 19;
    bool graveSpawned_ = false;
};

// ============================================================================
// 7b. snow_giant_mouse_grave (5000 HP, 60s Blocked-cell totem)
// ============================================================================
class SnowGiantMouseGrave final : public EnemyBase {
public:
    void OnCreate(BattleWorld& world) override {
        EnemyBase::OnCreate(world);
        enemyId = "snow_giant_mouse_grave";
        hp = 5000.0f;
        maxHp = 5000.0f;
        moveSpeed = 0.0f;
        atk = 0.0f;
        ashProof = true;
        specialAsh = true;
        feature = TargetFeature::Land;
        spriteName = "spr_snow_giant_mouse_grave";
        timer = 0;
        clearTimer_ = 0;
        gridClaimed_ = false;
        terrainClaimed_ = false;
        state = EnemyState::Appear;
        drawAlpha = 1.0f;
        const GridCoord gp0 = world.WorldToGrid(x, y);
        if (gp0.col >= 0 && gp0.col < world.GetCols() &&
            gp0.row >= 0 && gp0.row < world.GetRows()) {
            if (GridCell* cell = world.GetCellMutable(gp0.col, gp0.row)) {
                if (cell->terrain != TerrainType::Blocked) {
                    savedTerrain_ = cell->terrain;
                    cell->terrain = TerrainType::Blocked;
                    terrainClaimed_ = true;
                }
            }
            claimedCol_ = gp0.col;
            claimedRow_ = gp0.row;
            gridClaimed_ = true;
        }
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
        if (flashValue > 0.0f) {
            flashValue = std::max(0.0f, flashValue - 10.0f);
        }
        const GridCoord gp = world.WorldToGrid(x, y);
        if (!gridClaimed_ &&
            gp.col >= 0 && gp.col < world.GetCols() &&
            gp.row >= 0 && gp.row < world.GetRows()) {
            if (GridCell* cell = world.GetCellMutable(gp.col, gp.row)) {
                if (cell->terrain != TerrainType::Blocked) {
                    savedTerrain_ = cell->terrain;
                    cell->terrain = TerrainType::Blocked;
                    terrainClaimed_ = true;
                }
            }
            claimedCol_ = gp.col;
            claimedRow_ = gp.row;
            gridClaimed_ = true;
        }
        gridCol = gp.col;
        gridRow = gp.row;
        if (hp <= 0.0f) return;
        ++timer;
        if (state == EnemyState::Appear) {
            if (timer >= 6 * 5 - 1) {
                timer = 0;
                state = EnemyState::Idle;
            }
        } else {
            ++clearTimer_;
            if (clearTimer_ >= 60 * 60) {
                hp = 0.0f;
                state = EnemyState::Dead;
                timer = 0;
            }
        }
    }

    void OnDie(BattleWorld& world) override {
        RestoreTerrain(world);
    }

private:
    void RestoreTerrain(BattleWorld& world) {
        if (terrainClaimed_) {
            if (GridCell* cell = world.GetCellMutable(claimedCol_, claimedRow_)) {
                if (cell->terrain == TerrainType::Blocked) {
                    cell->terrain = savedTerrain_;
                }
            }
            terrainClaimed_ = false;
        }
    }

    int clearTimer_ = 0;
    bool gridClaimed_ = false;
    int claimedCol_ = -1;
    int claimedRow_ = -1;
    bool terrainClaimed_ = false;
    TerrainType savedTerrain_ = TerrainType::Normal;
};

// ============================================================================
// 8. seal_mouse (digs underground, surfaces left, stuns 3s, walks right)
// ============================================================================
class SealMouse final : public EnemyBase {
public:
    SealMouse() {
        enemyId = "seal_mouse";
        hp = 450.0f;
        maxHp = 450.0f;
    }

    void OnCreate(BattleWorld& world) override {
        EnemyBase::OnCreate(world);
        enemyId = "seal_mouse";
        moveSpeed = 0.9f;
        atk = 10.0f;
        atkCycle = 36;
        attackRange = -90.0f;
        ashProof = false;
        specialAsh = true;
        canUseLadder = false;
        feature = TargetFeature::Underground;
        state = EnemyState::Dig;
        spriteName = "spr_seal_mouse_dig";
        drawScaleX = -1.0f;
        timer = 0;
        attackTimer = 0;
        animTimer_ = 0;
    }

    void OnStep(BattleWorld& world) override {
        if (!alive || world.IsPaused()) return;
        TickBasicStatuses(*this);
        const GridCoord gc = world.WorldToGrid(x, y);
        gridCol = gc.col;
        gridRow = gc.row;
        if (hp <= 0.0f) {
            spriteName = "spr_seal_mouse";
            if (state != EnemyState::Dead) {
                timer = 0;
                state = EnemyState::Dead;
                targetCardId = kInvalidEntityId;
            }
            return;
        }
        if (isFrozen || isScare || isStun) return;
        const int flashSpeed = isSlowdown ? 12 : 6;
        const float currentSpeed = isSlowdown ? moveSpeed * 0.5f : moveSpeed;

        if (state == EnemyState::Dig) {
            x -= currentSpeed;
            ++animTimer_;
            if (x <= kGridOffsetX - 20.0f) {
                state = EnemyState::Appear;
                spriteName = "spr_seal_mouse_appear";
                animTimer_ = 0;
            }
        }
        if (state == EnemyState::Appear) {
            feature = TargetFeature::Land;
            ++animTimer_;
            if (animTimer_ >= flashSpeed * 14) {
                state = EnemyState::Acting;
                spriteName = "spr_seal_mouse_stun";
                animTimer_ = 0;
            }
        }
        if (state == EnemyState::Acting) {
            ++animTimer_;
            if (animTimer_ >= flashSpeed * 30) {
                state = EnemyState::Normal;
                spriteName = "spr_seal_mouse";
                animTimer_ = 0;
                moveSpeed = -0.15f;
                targetCardId = kInvalidEntityId;
                attackTimer = 0;
                timer = 0;
            }
        }
        if (state == EnemyState::Normal) {
            ++timer;
            x -= currentSpeed * moveSpeedModify;
            CardBase* target = FindRightwardTarget(world, gridRow, x, 90.0f, false);
            if (target != nullptr) {
                state = EnemyState::Attack;
                targetCardId = target->id;
                attackTimer = 0;
                timer = 0;
            }
        } else if (state == EnemyState::Attack) {
            CardBase* target = world.FindCard(targetCardId);
            if (target == nullptr || !target->alive || target->hp <= 0.0f ||
                target->gridRow != gridRow) {
                target = FindRightwardTarget(world, gridRow, x, 90.0f, false);
                if (target == nullptr) {
                    state = EnemyState::Normal;
                    targetCardId = kInvalidEntityId;
                    attackTimer = 0;
                    timer = 0;
                    return;
                }
                targetCardId = target->id;
            }
            const int cycle = isSlowdown ? atkCycle * 2 : atkCycle;
            ++attackTimer;
            if (attackTimer >= cycle) {
                attackTimer = 0;
                if (target != nullptr && !target->invincible) {
                    target->OnDamaged(world, atk);
                    BattleEventBus::Instance().EmitSfx("snd_chomp1", 0.6f);
                }
            }
        }
        const GridCoord after = world.WorldToGrid(x, y);
        if (after.valid) {
            gridCol = after.col;
            gridRow = after.row;
        }
    }

private:
    int animTimer_ = 0;
};

// ============================================================================
// BOSS 1: olaf_mouse (50,000 HP)
// ============================================================================
class OlafMouseBoss final : public EnemyBase {
public:
    OlafMouseBoss() {
        enemyId = "olaf_mouse";
        hp = 50000.0f;
        maxHp = 50000.0f;
    }

    void OnCreate(BattleWorld& world) override {
        EnemyBase::OnCreate(world);
        enemyId = "olaf_mouse";
        isBoss = true;
        ashProof = true;
        specialAsh = true;
        moveSpeed = 0.0f;
        feature = TargetFeature::Land;
        spriteName = "spr_olaf_mouse_idle";
        bossState = BossState::Appear;
        state = EnemyState::Normal;
        timer = 0;
        appear_ = false;
        skillCount_ = 0;
        drawScaleX = 1.0f;
        drawAlpha = 1.0f;
        moveVx_ = 0.0f;
        moveVy_ = 0.0f;
        targetX_ = 0.0f;
        targetY_ = 0.0f;
    }

    void OnStep(BattleWorld& world) override {
        if (!alive || world.IsPaused()) return;
        ClearBossControlStatuses(*this);
        if (hp <= 0.0f && bossState != BossState::Death) {
            timer = 0;
            bossState = BossState::Death;
            targetCardId = kInvalidEntityId;
        }
        const int rows = std::max(1, world.GetRows());
        const int cols = std::max(1, world.GetCols());
        if (!appear_) {
            const int row = world.NextRandomInt(0, rows - 1);
            const WorldPos p = world.GridToWorld(9, row);
            x = p.x - 90.0f;
            y = p.y + 30.0f;
            drawScaleX = 1.0f;
            drawAlpha = 1.0f;
            timer = 0;
            bossState = BossState::Appear;
            appear_ = true;
            feature = TargetFeature::Land;
        }

        feature = TargetFeature::Land;
        switch (bossState) {
            case BossState::Idle: {
                spriteName = "spr_olaf_mouse_idle";
                if (timer >= 300) {
                    timer = 0;
                    if (skillCount_ == 2) {
                        bossState = BossState::Skill3;
                    } else {
                        bossState = BossState::Disappear;
                    }
                }
                break;
            }
            case BossState::Appear: {
                spriteName = "spr_olaf_mouse_appear";
                if (timer >= 10 * 5 - 1) {
                    timer = 0;
                    if (skillCount_ == 0) bossState = BossState::Skill1;
                    else if (skillCount_ == 1) bossState = BossState::Skill2;
                    else bossState = BossState::Skill3;
                }
                break;
            }
            case BossState::Skill1: {
                spriteName = "spr_olaf_mouse_skill_1";
                if (timer == 6 * 5) {
                    const int r = ClampI(gridRow, 0, rows - 1);
                    const int firstCol = std::max(0, cols - 4);
                    for (int c = firstCol; c < cols; ++c) {
                        DestroyCardsInCell(world, c, r, true, false);
                    }
                }
                if (timer == 16 * 5) {
                    const int r = ClampI(gridRow, 0, rows - 1);
                    DestroyCardsInCell(world, 0, r, true, false);
                }
                if (timer >= 21 * 5 - 1) {
                    const int r = ClampI(gridRow, 0, rows - 1);
                    const WorldPos p = world.GridToWorld(1, r);
                    x = p.x - 90.0f;
                    y = p.y + 30.0f;
                    drawScaleX = -1.0f;
                    timer = 0;
                    skillCount_ = 1;
                    bossState = BossState::Idle;
                }
                break;
            }
            case BossState::Skill2: {
                spriteName = "spr_olaf_mouse_skill_2";
                if (timer == 10 * 5) {
                    const int c0 = ClampI(gridCol, 0, cols - 1);
                    const int r0 = ClampI(gridRow, 0, rows - 1);
                    for (const auto& up : world.GetCards()) {
                        CardBase* c = up.get();
                        if (!c || !c->alive || c->hp <= 0.0f) continue;
                        if (std::abs(c->gridCol - c0) > 1 || std::abs(c->gridRow - r0) > 1) {
                            continue;
                        }
                        if (c->cardId == "player" || IsCoffeeCard(*c) || c->invincible ||
                            c->cardId == "cotton_candy") {
                            continue;
                        }
                        c->frozenTimer = std::max(c->frozenTimer, 30 * 60);
                        c->iceTimer = std::max(c->iceTimer, 60 * 60);
                        c->isFrozen = true;
                        c->isSlowdown = true;
                    }
                }
                if (timer >= 16 * 5 - 1) {
                    timer = 0;
                    skillCount_ = 2;
                    bossState = BossState::Idle;
                }
                break;
            }
            case BossState::Skill3: {
                spriteName = "spr_olaf_mouse_skill_3";
                if (timer == 6 * 5) {
                    const int r = ClampI(gridRow, 0, rows - 1);
                    const int lastCol = std::min(4, cols - 1);
                    for (int c = 0; c <= lastCol; ++c) {
                        DestroyCardsInCell(world, c, r, true, false);
                    }
                }
                if (timer >= 19 * 5 - 1) {
                    const int r = ClampI(gridRow, 0, rows - 1);
                    const WorldPos p = world.GridToWorld(1, r);
                    x = p.x - 90.0f;
                    y = p.y + 30.0f;
                    drawScaleX = -1.0f;
                    timer = 0;
                    skillCount_ = 0;
                    bossState = BossState::Idle;
                }
                break;
            }
            case BossState::Disappear: {
                feature = TargetFeature::Underground;
                if (timer <= 14 * 5 - 1) {
                    spriteName = "spr_olaf_mouse_disappear";
                } else {
                    spriteName = "spr_olaf_mouse_move";
                }
                if (timer == 14 * 5 - 1) {
                    const int row = world.NextRandomInt(0, rows - 1);
                    const int tc = (skillCount_ == 1) ? 5 : 9;
                    const WorldPos p = world.GridToWorld(tc, row);
                    targetX_ = p.x - 90.0f;
                    targetY_ = p.y + 30.0f;
                    moveVx_ = (targetX_ - x) / 120.0f;
                    moveVy_ = (targetY_ - y) / 120.0f;
                }
                if (timer > 14 * 5 - 1 && timer < 120 + 14 * 5 - 1) {
                    x += moveVx_;
                    y += moveVy_;
                }
                if (timer == 120 + 14 * 5 - 1) {
                    x = targetX_;
                    y = targetY_;
                    if (drawScaleX < 0.0f) drawScaleX = 1.0f;
                    timer = 0;
                    bossState = BossState::Appear;
                    break;
                }
                break;
            }
            case BossState::Death: {
                spriteName = "spr_olaf_mouse_death";
                if (timer >= 140) {
                    drawAlpha = std::max(0.0f, drawAlpha - 0.1f);
                }
                if (drawAlpha <= 0.0f) {
                    alive = false;
                }
                break;
            }
            default:
                break;
        }
        ++timer;
        if (!alive) return;
        const GridCoord gc = world.WorldToGrid(x, y);
        gridCol = gc.col;
        gridRow = gc.row;
    }

private:
    bool appear_ = false;
    int skillCount_ = 0;
    float moveVx_ = 0.0f;
    float moveVy_ = 0.0f;
    float targetX_ = 0.0f;
    float targetY_ = 0.0f;
};

// ============================================================================
// BOSS 2: ice_giant_mouse (80,000 HP)
// ============================================================================
class IceGiantMouseBoss final : public EnemyBase {
public:
    IceGiantMouseBoss() {
        enemyId = "ice_giant_mouse";
        hp = 80000.0f;
        maxHp = 80000.0f;
    }

    void OnCreate(BattleWorld& world) override {
        EnemyBase::OnCreate(world);
        enemyId = "ice_giant_mouse";
        isBoss = true;
        ashProof = true;
        specialAsh = true;
        moveSpeed = 0.0f;
        feature = TargetFeature::Land;
        spriteName = "spr_ice_giant_mouse_idle";
        bossState = BossState::Appear;
        state = EnemyState::Normal;
        timer = 0;
        appear_ = false;
        skillCount_ = 0;
        skill2Phase_ = 0;
        jumpDuration_ = 65;
        jumpHeight_ = kGridCellSizeY * 0.9f;
        jumpStartX_ = 0.0f;
        jumpStartY_ = 0.0f;
        jumpTargetX_ = 0.0f;
        jumpTargetY_ = 0.0f;
        drawAlpha = 1.0f;
        drawScaleX = 1.0f;
    }

    void OnStep(BattleWorld& world) override {
        if (!alive || world.IsPaused()) return;
        ClearBossControlStatuses(*this);
        if (hp <= 0.0f && bossState != BossState::Death) {
            timer = 0;
            bossState = BossState::Death;
            targetCardId = kInvalidEntityId;
        }
        const int rows = std::max(1, world.GetRows());
        const int cols = std::max(1, world.GetCols());
        if (!appear_) {
            const int row = world.NextRandomInt(0, rows - 1);
            const WorldPos p = world.GridToWorld(10, row);
            x = p.x - 90.0f;
            y = p.y + 30.0f;
            drawScaleX = 1.0f;
            drawAlpha = 1.0f;
            timer = 0;
            bossState = BossState::Appear;
            appear_ = true;
        }

        switch (bossState) {
            case BossState::Idle: {
                spriteName = "spr_ice_giant_mouse_idle";
                const int idleWait = (skill2Phase_ == 1) ? 30 : 240;
                if (timer >= idleWait) {
                    timer = 0;
                    bossState = BossState::Disappear;
                }
                break;
            }
            case BossState::Appear: {
                spriteName = "spr_ice_giant_mouse_idle";
                if (timer >= 10 * 5 - 1) {
                    timer = 0;
                    if (skill2Phase_ == 1) {
                        bossState = BossState::Skill2;
                    } else if (skillCount_ == 0) {
                        bossState = BossState::Skill1;
                        skillCount_ = 1;
                    } else if (skillCount_ == 1) {
                        bossState = BossState::Skill2;
                        skillCount_ = 2;
                    } else {
                        bossState = BossState::Skill3;
                        skillCount_ = 0;
                    }
                }
                break;
            }
            case BossState::Skill1: {
                spriteName = "spr_ice_giant_mouse_skill_1";
                if (timer == 10 * 5) {
                    const int total = cols * rows;
                    std::vector<int> cells;
                    cells.reserve(static_cast<size_t>(total));
                    for (int i = 0; i < total; ++i) cells.push_back(i);
                    const int pickCount = std::min(5, total);
                    for (int n = 0; n < pickCount && !cells.empty(); ++n) {
                        const int idx = world.NextRandomInt(0, static_cast<int>(cells.size()) - 1);
                        const int flat = cells[static_cast<size_t>(idx)];
                        cells.erase(cells.begin() + idx);
                        const int col = flat % cols;
                        const int row = flat / cols;
                        DestroyCardsInCell(world, col, row, false, true);
                        const WorldPos p = world.GridToWorld(col, row);
                        SpawnSubEnemy(world, "ice_giant_mouse_ice_spike", row, p.x,
                                      p.y + 30.0f);
                    }
                }
                if (timer >= 21 * 5 - 1) {
                    timer = 0;
                    bossState = BossState::Idle;
                }
                break;
            }
            case BossState::Skill2: {
                spriteName = "spr_ice_giant_mouse_skill_2";
                if (timer == 8 * 5) {
                    const GridCoord gc = world.WorldToGrid(x, y);
                    const int frontCol = gc.col - 1;
                    if (frontCol >= 0 && frontCol < cols) {
                        const bool enhanced = (skill2Phase_ == 1);
                        for (int dr = -1; dr <= 1; dr += 2) {
                            const int r = gc.row + dr;
                            if (r < 0 || r >= rows) continue;
                            PendingSnowSpawn cfg{};
                            cfg.kind = 2;
                            cfg.colF = static_cast<float>(frontCol);
                            cfg.rowF = static_cast<float>(r);
                            cfg.xSpeed = -1.0f;
                            cfg.ySpeed = 0.0f;
                            cfg.enhanced = enhanced;
                            g_pendingSnowSpawn = cfg;
                            world.SpawnEnemy("ice_giant_mouse_snow_devil", r,
                                             world.GridToWorld(frontCol, r).x);
                            g_pendingSnowSpawn = PendingSnowSpawn{};
                        }
                    }
                }
                if (timer >= 18 * 5 - 1) {
                    timer = 0;
                    if (skill2Phase_ == 0) skill2Phase_ = 1;
                    else skill2Phase_ = 0;
                    bossState = BossState::Idle;
                }
                break;
            }
            case BossState::Skill3: {
                spriteName = "spr_ice_giant_mouse_skill_3";
                if (timer == 10 * 5) {
                    const GridCoord gc = world.WorldToGrid(x, y);
                    const int centerCol = gc.col - 1;
                    const int centerRow = gc.row;
                    for (int dc = -1; dc <= 1; ++dc) {
                        for (int dr = -1; dr <= 1; ++dr) {
                            const int col = centerCol + dc;
                            const int row = centerRow + dr;
                            if (col < 0 || col >= cols || row < 0 || row >= rows) continue;
                            const int destroyed =
                                DestroyCardsInCell(world, col, row, false, true);
                            if (destroyed > 0) {
                                const WorldPos p = world.GridToWorld(col, row);
                                SpawnSubEnemy(world, "ice_giant_mouse_ice_barrier", row,
                                              p.x, p.y);
                            }
                        }
                    }
                }
                if (timer >= 18 * 5 - 1) {
                    timer = 0;
                    bossState = BossState::Idle;
                }
                break;
            }
            case BossState::Disappear: {
                spriteName = "spr_ice_giant_mouse_move";
                if (timer == 1) {
                    int mvCol = 9;
                    int mvRow = world.NextRandomInt(0, rows - 1);
                    const int innerLo = 1;
                    const int innerHi = std::max(1, std::min(rows - 2, rows - 1));
                    if (skill2Phase_ == 1 || skillCount_ == 1) {
                        mvCol = 7;
                        mvRow = world.NextRandomInt(innerLo, std::max(innerLo, innerHi));
                    } else if (skillCount_ == 2) {
                        mvCol = 5;
                        mvRow = world.NextRandomInt(innerLo, std::max(innerLo, innerHi));
                    }
                    const WorldPos p = world.GridToWorld(mvCol, mvRow);
                    jumpStartX_ = x;
                    jumpStartY_ = y;
                    jumpTargetX_ = p.x - 90.0f;
                    jumpTargetY_ = p.y + 30.0f;
                }
                if (timer >= 1 && timer <= jumpDuration_) {
                    const float t = static_cast<float>(timer) /
                                    static_cast<float>(jumpDuration_);
                    x = jumpStartX_ + (jumpTargetX_ - jumpStartX_) * t;
                    y = jumpStartY_ + (jumpTargetY_ - jumpStartY_) * t -
                        std::sin(t * kPi) * jumpHeight_;
                }
                if (timer == jumpDuration_) {
                    x = jumpTargetX_;
                    y = jumpTargetY_;
                    timer = 0;
                    bossState = BossState::Appear;
                }
                break;
            }
            case BossState::Death: {
                spriteName = "spr_ice_giant_mouse_death";
                if (timer >= 40) {
                    drawAlpha = std::max(0.0f, drawAlpha - 0.1f);
                }
                if (drawAlpha <= 0.0f) {
                    alive = false;
                }
                break;
            }
            default:
                break;
        }
        ++timer;
        if (!alive) return;
        const GridCoord gc = world.WorldToGrid(x, y);
        gridCol = gc.col;
        gridRow = gc.row;
    }

private:
    bool appear_ = false;
    int skillCount_ = 0;
    int skill2Phase_ = 0;
    int jumpDuration_ = 65;
    float jumpHeight_ = 0.0f;
    float jumpStartX_ = 0.0f;
    float jumpStartY_ = 0.0f;
    float jumpTargetX_ = 0.0f;
    float jumpTargetY_ = 0.0f;
};

// ============================================================================
// BOSS 2 sub-entity: ice_giant_mouse_ice_spike (5000 HP, 30s Blocked cell)
// ============================================================================
class IceGiantIceSpike final : public EnemyBase {
public:
    void OnCreate(BattleWorld& world) override {
        EnemyBase::OnCreate(world);
        enemyId = "ice_giant_mouse_ice_spike";
        hp = 5000.0f;
        maxHp = 5000.0f;
        moveSpeed = 0.0f;
        atk = 0.0f;
        ashProof = true;
        specialAsh = true;
        feature = TargetFeature::Land;
        spriteName = "spr_ice_giant_mouse_ice_spike";
        state = EnemyState::Appear;
        timer = 0;
        clearTimer_ = 0;
        phase_ = 0; // 0=appear 1=anim 2=death
        gridClaimed_ = false;
        terrainClaimed_ = false;
        drawAlpha = 1.0f;
        const GridCoord gp0 = world.WorldToGrid(x, y);
        if (gp0.col >= 0 && gp0.col < world.GetCols() &&
            gp0.row >= 0 && gp0.row < world.GetRows()) {
            if (GridCell* cell = world.GetCellMutable(gp0.col, gp0.row)) {
                if (cell->terrain != TerrainType::Blocked) {
                    savedTerrain_ = cell->terrain;
                    cell->terrain = TerrainType::Blocked;
                    terrainClaimed_ = true;
                }
            }
            claimedCol_ = gp0.col;
            claimedRow_ = gp0.row;
            gridClaimed_ = true;
        }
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
        if (flashValue > 0.0f) {
            flashValue = std::max(0.0f, flashValue - 10.0f);
        }
        const GridCoord gp = world.WorldToGrid(x, y);
        if (!gridClaimed_ &&
            gp.col >= 0 && gp.col < world.GetCols() &&
            gp.row >= 0 && gp.row < world.GetRows()) {
            if (GridCell* cell = world.GetCellMutable(gp.col, gp.row)) {
                if (cell->terrain != TerrainType::Blocked) {
                    savedTerrain_ = cell->terrain;
                    cell->terrain = TerrainType::Blocked;
                    terrainClaimed_ = true;
                }
            }
            claimedCol_ = gp.col;
            claimedRow_ = gp.row;
            gridClaimed_ = true;
        }
        if (gp.valid) {
            gridCol = gp.col;
            gridRow = gp.row;
        }
        if (hp <= 0.0f) return;
        ++timer;
        if (phase_ == 0) {
            state = EnemyState::Appear;
            if (timer >= 6 * 5 - 1) {
                timer = 0;
                phase_ = 1;
                state = EnemyState::Normal;
                DestroyCardsInCell(world, gridCol, gridRow, false, true);
            }
        } else if (phase_ == 1) {
            state = EnemyState::Normal;
            ++clearTimer_;
            if (clearTimer_ >= 30 * 60) {
                hp = 0.0f;
                phase_ = 2;
                state = EnemyState::Dead;
                timer = 0;
            }
        } else {
            state = EnemyState::Dead;
        }
    }

    void OnDie(BattleWorld& world) override {
        RestoreTerrain(world);
    }

private:
    void RestoreTerrain(BattleWorld& world) {
        if (terrainClaimed_) {
            if (GridCell* cell = world.GetCellMutable(claimedCol_, claimedRow_)) {
                if (cell->terrain == TerrainType::Blocked) {
                    cell->terrain = savedTerrain_;
                }
            }
            terrainClaimed_ = false;
        }
    }

    int clearTimer_ = 0;
    int phase_ = 0;
    bool gridClaimed_ = false;
    int claimedCol_ = -1;
    int claimedRow_ = -1;
    bool terrainClaimed_ = false;
    TerrainType savedTerrain_ = TerrainType::Normal;
};

// ============================================================================
// BOSS 2 sub-entity: ice_giant_mouse_ice_barrier (unattackable 30s blocker)
// ============================================================================
class IceGiantIceBarrier final : public EnemyBase {
public:
    void OnCreate(BattleWorld& world) override {
        EnemyBase::OnCreate(world);
        enemyId = "ice_giant_mouse_ice_barrier";
        hp = 1.0f;
        maxHp = 1.0f;
        moveSpeed = 0.0f;
        atk = 0.0f;
        ashProof = true;
        specialAsh = true;
        feature = TargetFeature::Land;
        spriteName = "spr_ice_giant_mouse_ice_barrier";
        timer = 0;
        gridClaimed_ = false;
        terrainClaimed_ = false;
        state = EnemyState::Normal;
        drawAlpha = 1.0f;
        const GridCoord gp0 = world.WorldToGrid(x, y);
        if (gp0.col >= 0 && gp0.col < world.GetCols() &&
            gp0.row >= 0 && gp0.row < world.GetRows()) {
            if (GridCell* cell = world.GetCellMutable(gp0.col, gp0.row)) {
                if (cell->terrain != TerrainType::Blocked) {
                    savedTerrain_ = cell->terrain;
                    cell->terrain = TerrainType::Blocked;
                    terrainClaimed_ = true;
                }
            }
            claimedCol_ = gp0.col;
            claimedRow_ = gp0.row;
            gridClaimed_ = true;
        }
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
        const GridCoord gp = world.WorldToGrid(x, y);
        if (!gridClaimed_ &&
            gp.col >= 0 && gp.col < world.GetCols() &&
            gp.row >= 0 && gp.row < world.GetRows()) {
            if (GridCell* cell = world.GetCellMutable(gp.col, gp.row)) {
                if (cell->terrain != TerrainType::Blocked) {
                    savedTerrain_ = cell->terrain;
                    cell->terrain = TerrainType::Blocked;
                    terrainClaimed_ = true;
                }
            }
            claimedCol_ = gp.col;
            claimedRow_ = gp.row;
            gridClaimed_ = true;
        }
        if (gp.valid) {
            gridCol = gp.col;
            gridRow = gp.row;
        }
        ++timer;
        if (timer >= 30 * 60) {
            // Keep alive=true so CleanupDeadEntities invokes OnDie and restores terrain.
            hp = 0.0f;
            state = EnemyState::Dead;
        }
    }

    void OnDie(BattleWorld& world) override {
        if (terrainClaimed_) {
            if (GridCell* cell = world.GetCellMutable(claimedCol_, claimedRow_)) {
                if (cell->terrain == TerrainType::Blocked) {
                    cell->terrain = savedTerrain_;
                }
            }
            terrainClaimed_ = false;
        }
    }

private:
    bool gridClaimed_ = false;
    int claimedCol_ = -1;
    int claimedRow_ = -1;
    bool terrainClaimed_ = false;
    TerrainType savedTerrain_ = TerrainType::Normal;
};

// ============================================================================
// BOSS 2 sub-entity: ice_giant_mouse_snow_devil
// ============================================================================
class IceGiantSnowDevil final : public EnemyBase {
public:
    void OnCreate(BattleWorld& world) override {
        EnemyBase::OnCreate(world);
        enemyId = "ice_giant_mouse_snow_devil";
        hp = 1.0f;
        maxHp = 1.0f;
        moveSpeed = 0.0f;
        atk = 0.0f;
        ashProof = true;
        specialAsh = true;
        feature = TargetFeature::Air;
        spriteName = "spr_ice_giant_mouse_snow_devil";
        xSpeed_ = -1.0f;
        ySpeed_ = 0.0f;
        enhanced_ = false;
        colF_ = 8.0f;
        rowF_ = 3.0f;
        if (g_pendingSnowSpawn.kind == 2) {
            colF_ = g_pendingSnowSpawn.colF;
            rowF_ = g_pendingSnowSpawn.rowF;
            xSpeed_ = g_pendingSnowSpawn.xSpeed;
            ySpeed_ = g_pendingSnowSpawn.ySpeed;
            enhanced_ = g_pendingSnowSpawn.enhanced;
        }
        phase_ = 0; // 0=appear 1=move 2=vanish
        animTimer_ = 0;
        animFrame_ = 0;
        drawAlpha = 0.0f;
        depth = -750.0f;
        contactFrames_.clear();
        barrierCells_.clear();
        gridCol = static_cast<int>(std::floor(colF_));
        gridRow = static_cast<int>(std::floor(rowF_));
        x = kGridOffsetX + (colF_ + 0.5f) * kGridCellSizeX;
        y = kGridOffsetY + (rowF_ + 0.9f) * kGridCellSizeY;
    }

    float OnTakeDamage(BattleWorld& /*world*/, float /*amount*/, DamageType /*type*/) override {
        return 0.0f;
    }

    void OnStep(BattleWorld& world) override {
        if (!alive || world.IsPaused()) return;
        ++animTimer_;
        if (animTimer_ >= 5) {
            animTimer_ = 0;
            animFrame_ = (animFrame_ + 1) % 12;
        }
        const int cols = world.GetCols();
        const int rows = world.GetRows();
        if (phase_ == 0) {
            drawAlpha = std::min(1.0f, drawAlpha + 0.04f);
            if (drawAlpha >= 1.0f) {
                drawAlpha = 1.0f;
                phase_ = 1;
            }
        } else if (phase_ == 2) {
            drawAlpha -= 0.04f;
            if (drawAlpha <= 0.0f) {
                drawAlpha = 0.0f;
                alive = false;
                return;
            }
        } else {
            colF_ += xSpeed_ / kGridCellSizeX;
            rowF_ += ySpeed_ / kGridCellSizeY;
            const int col = static_cast<int>(std::floor(colF_));
            const int row = static_cast<int>(std::floor(rowF_));
            if (col >= 0 && col < cols && row >= 0 && row < rows) {
                std::vector<EntityId> touched;
                for (const auto& up : world.GetCards()) {
                    CardBase* c = up.get();
                    if (!c || !c->alive || c->hp <= 0.0f) continue;
                    if (c->gridCol != col || c->gridRow != row) continue;
                    if (IsProtectedBossCard(*c, false, true, true)) continue;
                    touched.push_back(c->id);
                    const int frames = ++contactFrames_[c->id];
                    if (frames >= 3) {
                        if (enhanced_) {
                            const int key = c->gridCol * 1000 + c->gridRow;
                            if (barrierCells_.count(key) == 0) {
                                barrierCells_.insert(key);
                                const WorldPos p =
                                    world.GridToWorld(c->gridCol, c->gridRow);
                                SpawnSubEnemy(world, "ice_giant_mouse_ice_barrier",
                                              c->gridRow, p.x, p.y);
                            }
                        }
                        contactFrames_.erase(c->id);
                        c->hp = 0.0f;
                        c->alive = false;
                    }
                }
                for (auto it = contactFrames_.begin(); it != contactFrames_.end();) {
                    if (std::find(touched.begin(), touched.end(), it->first) == touched.end()) {
                        it = contactFrames_.erase(it);
                    } else {
                        ++it;
                    }
                }
            }
            if (col < 0 || col >= cols || row < 0 || row >= rows) {
                phase_ = 2;
            }
        }
        x = kGridOffsetX + (colF_ + 0.5f) * kGridCellSizeX;
        y = kGridOffsetY + (rowF_ + 0.9f) * kGridCellSizeY;
        gridCol = static_cast<int>(std::floor(colF_));
        gridRow = static_cast<int>(std::floor(rowF_));
    }

private:
    float colF_ = 8.0f;
    float rowF_ = 3.0f;
    float xSpeed_ = -1.0f;
    float ySpeed_ = 0.0f;
    bool enhanced_ = false;
    int phase_ = 0;
    int animTimer_ = 0;
    int animFrame_ = 0;
    std::unordered_map<EntityId, int> contactFrames_;
    std::unordered_set<int> barrierCells_;
};

// ============================================================================
// BOSS 3: elsa_mouse (100,000 HP, permanently Air)
// ============================================================================
class ElsaMouseBoss final : public EnemyBase {
public:
    ElsaMouseBoss() {
        enemyId = "elsa_mouse";
        hp = 100000.0f;
        maxHp = 100000.0f;
        feature = TargetFeature::Air;
    }

    void OnCreate(BattleWorld& world) override {
        EnemyBase::OnCreate(world);
        enemyId = "elsa_mouse";
        isBoss = true;
        ashProof = true;
        specialAsh = true;
        moveSpeed = 0.0f;
        feature = TargetFeature::Air;
        spriteName = "spr_elsa_mouse_idle";
        bossState = BossState::Appear;
        state = EnemyState::Normal;
        timer = 0;
        appear_ = false;
        firstAppear_ = true;
        skillCount_ = 0;
        skill2Phase_ = 0;
        drawAlpha = 1.0f;
        drawScaleX = 1.0f;
        mvTargetX_ = 0.0f;
        mvTargetY_ = 0.0f;
        xMove_ = 0.0f;
        yMove_ = 0.0f;
    }

    void OnStep(BattleWorld& world) override {
        if (!alive || world.IsPaused()) return;
        ClearBossControlStatuses(*this);
        feature = TargetFeature::Air;
        if (hp <= 0.0f && bossState != BossState::Death) {
            timer = 0;
            bossState = BossState::Death;
            targetCardId = kInvalidEntityId;
        }
        const int rows = std::max(1, world.GetRows());
        const int cols = std::max(1, world.GetCols());
        if (!appear_) {
            const WorldPos p = world.GridToWorld(5, 3);
            x = p.x - 90.0f;
            y = p.y + 30.0f;
            drawScaleX = 1.0f;
            drawAlpha = 1.0f;
            timer = 0;
            bossState = BossState::Appear;
            appear_ = true;
        }

        switch (bossState) {
            case BossState::Idle: {
                spriteName = "spr_elsa_mouse_idle";
                const int idleWait = (skill2Phase_ == 1) ? 30 : 240;
                if (timer >= idleWait) {
                    timer = 0;
                    bossState = BossState::Disappear;
                }
                break;
            }
            case BossState::Appear: {
                if (firstAppear_) {
                    spriteName = "spr_elsa_mouse_appear";
                    if (timer < 11 * 5 - 1) {
                        break;
                    }
                    firstAppear_ = false;
                }
                timer = 0;
                if (skill2Phase_ == 1) {
                    bossState = BossState::Skill2;
                } else if (skillCount_ == 0) {
                    bossState = BossState::Skill1;
                    skillCount_ = 1;
                } else if (skillCount_ == 1) {
                    bossState = BossState::Skill2;
                    skillCount_ = 2;
                } else {
                    bossState = BossState::Skill3;
                    skillCount_ = 0;
                }
                break;
            }
            case BossState::Skill1: {
                spriteName = "spr_elsa_mouse_skill_1";
                if (timer == 10 * 5) {
                    const int total = cols * rows;
                    std::vector<int> cells;
                    cells.reserve(static_cast<size_t>(total));
                    for (int i = 0; i < total; ++i) cells.push_back(i);
                    const int pickCount = std::min(5, total);
                    for (int n = 0; n < pickCount && !cells.empty(); ++n) {
                        const int idx = world.NextRandomInt(0, static_cast<int>(cells.size()) - 1);
                        const int flat = cells[static_cast<size_t>(idx)];
                        cells.erase(cells.begin() + idx);
                        const int col = flat % cols;
                        const int row = flat / cols;
                        DestroyCardsInCell(world, col, row, false, true);
                        const WorldPos p = world.GridToWorld(col, row);
                        SpawnSubEnemy(world, "elsa_mouse_skill_1_bullet", row, p.x, p.y);
                    }
                }
                if (timer >= 28 * 5 - 1) {
                    timer = 0;
                    bossState = BossState::Idle;
                }
                break;
            }
            case BossState::Skill2: {
                spriteName = "spr_elsa_mouse_skill_2";
                static constexpr int kCastTimes[4] = {65, 75, 85, 95};
                for (int i = 0; i < 4; ++i) {
                    if (timer != kCastTimes[i]) continue;
                    const int centerRow = ClampI(gridRow, 0, rows - 1);
                    for (int dr = -1; dr <= 1; ++dr) {
                        const int targetRow = centerRow + dr;
                        if (targetRow < 0 || targetRow >= rows) continue;
                        const float rowY = world.GridToWorld(0, targetRow).y;
                        const float bx = x - 70.0f;
                        const float by = rowY - 15.0f;
                        SpawnSubEnemy(world, "elsa_mouse_skill_2_bullet", targetRow, bx, by);
                    }
                }
                if (timer >= 23 * 5 - 1) {
                    timer = 0;
                    if (skill2Phase_ == 0) skill2Phase_ = 1;
                    else skill2Phase_ = 0;
                    bossState = BossState::Idle;
                }
                break;
            }
            case BossState::Skill3: {
                spriteName = "spr_elsa_mouse_skill_3";
                if (timer == 10 * 5) {
                    const float colX = world.GridToWorld(7, 0).x;
                    const int bottomRow = rows - 1;
                    PendingSnowSpawn top{};
                    top.kind = 3;
                    top.colF = 7.0f;
                    top.rowF = 0.0f;
                    top.elsaTargetRow = 3.0f;
                    top.elsaMoveDir = -1;
                    g_pendingSnowSpawn = top;
                    world.SpawnEnemy("elsa_mouse_skill_3_bullet", 0, colX);
                    g_pendingSnowSpawn = PendingSnowSpawn{};

                    PendingSnowSpawn bottom{};
                    bottom.kind = 3;
                    bottom.colF = 7.0f;
                    bottom.rowF = static_cast<float>(bottomRow);
                    bottom.elsaTargetRow = 3.0f;
                    bottom.elsaMoveDir = 1;
                    g_pendingSnowSpawn = bottom;
                    world.SpawnEnemy("elsa_mouse_skill_3_bullet", bottomRow, colX);
                    g_pendingSnowSpawn = PendingSnowSpawn{};
                }
                if (timer >= 24 * 5 - 1) {
                    timer = 0;
                    bossState = BossState::Idle;
                }
                break;
            }
            case BossState::Disappear: {
                spriteName = "spr_elsa_mouse_move";
                if (timer == 1) {
                    WorldPos p{};
                    const int innerLo = 1;
                    const int innerHi = std::max(1, std::min(5, rows - 1));
                    if (skill2Phase_ == 1 || skillCount_ == 1) {
                        p = world.GridToWorld(10, world.NextRandomInt(innerLo, innerHi));
                    } else if (skillCount_ == 2) {
                        p = world.GridToWorld(8, 3);
                    } else {
                        p = world.GridToWorld(5, 3);
                    }
                    mvTargetX_ = p.x - 90.0f;
                    mvTargetY_ = p.y + 30.0f;
                    xMove_ = (mvTargetX_ - x) / 180.0f;
                    yMove_ = (mvTargetY_ - y) / 180.0f;
                }
                if (timer >= 1 && timer <= 180) {
                    x += xMove_;
                    y += yMove_;
                }
                if (timer == 180) {
                    x = mvTargetX_;
                    y = mvTargetY_;
                    timer = 0;
                    bossState = BossState::Appear;
                }
                break;
            }
            case BossState::Death: {
                spriteName = "spr_elsa_mouse_death";
                if (timer >= 150) {
                    drawAlpha = std::max(0.0f, drawAlpha - 0.1f);
                }
                if (drawAlpha <= 0.0f) {
                    alive = false;
                }
                break;
            }
            default:
                break;
        }
        ++timer;
        if (!alive) return;
        const GridCoord gc = world.WorldToGrid(x, y);
        gridCol = gc.col;
        gridRow = gc.row;
    }

private:
    bool appear_ = false;
    bool firstAppear_ = true;
    int skillCount_ = 0;
    int skill2Phase_ = 0;
    float mvTargetX_ = 0.0f;
    float mvTargetY_ = 0.0f;
    float xMove_ = 0.0f;
    float yMove_ = 0.0f;
};

// ============================================================================
// BOSS 3 sub-entity: elsa_mouse_skill_1_bullet (crystal VFX, 49 frames)
// ============================================================================
class ElsaSkill1Bullet final : public EnemyBase {
public:
    void OnCreate(BattleWorld& world) override {
        EnemyBase::OnCreate(world);
        enemyId = "elsa_mouse_skill_1_bullet";
        hp = 1.0f;
        maxHp = 1.0f;
        moveSpeed = 0.0f;
        atk = 0.0f;
        ashProof = true;
        specialAsh = true;
        feature = TargetFeature::Air;
        spriteName = "spr_elsa_mouse_skill_1_bullet";
        timer = 0;
        drawAlpha = 1.0f;
        state = EnemyState::Appear;
    }

    float OnTakeDamage(BattleWorld& /*world*/, float /*amount*/, DamageType /*type*/) override {
        return 0.0f;
    }

    void OnStep(BattleWorld& world) override {
        if (!alive || world.IsPaused()) return;
        ++timer;
        if (timer >= 10 * 5 - 1) {
            alive = false;
        }
    }
};

// ============================================================================
// BOSS 3 sub-entity: elsa_mouse_skill_2_bullet (14 speed, 50 dmg ice blade)
// ============================================================================
class ElsaSkill2Bullet final : public EnemyBase {
public:
    void OnCreate(BattleWorld& world) override {
        EnemyBase::OnCreate(world);
        (void)world;
        enemyId = "elsa_mouse_skill_2_bullet";
        hp = 1.0f;
        maxHp = 1.0f;
        moveSpeed = 0.0f;
        atk = 0.0f;
        ashProof = true;
        specialAsh = true;
        feature = TargetFeature::Air;
        spriteName = "spr_elsa_mouse_skill_2_bullet";
        row_ = gridRow;
        timer = 0;
        damage_ = 50.0f;
        speed_ = 14.0f;
        drawAlpha = 1.0f;
        state = EnemyState::Normal;
    }

    float OnTakeDamage(BattleWorld& /*world*/, float /*amount*/, DamageType /*type*/) override {
        return 0.0f;
    }

    void OnStep(BattleWorld& world) override {
        if (!alive || world.IsPaused()) return;
        ++timer;
        x -= speed_;
        const GridCoord gc = world.WorldToGrid(x, y);
        const int col = gc.col;
        if (col >= 0 && col < world.GetCols() && row_ >= 0 && row_ < world.GetRows()) {
            CardBase* target = PickEatOrderCard(world, col, row_);
            if (target != nullptr) {
                target->OnDamaged(world, damage_);
                alive = false;
                return;
            }
        }
        if (x < kGridOffsetX - 155.0f) {
            alive = false;
        }
    }

private:
    static CardBase* PickEatOrderCard(BattleWorld& world, int col, int row) {
        const GridCell* cell = world.GetCell(col, row);
        if (cell == nullptr) return nullptr;
        auto eligible = [](CardBase* c) -> bool {
            if (c == nullptr || !c->alive || c->hp <= 0.0f) return false;
            if (c->cardId == "player" || IsCoffeeCard(*c) || c->cardId == "cotton_candy" ||
                c->cardId == "soda_bubble" || c->invincible) {
                return false;
            }
            return true;
        };
        // eat_order: shield -> shield_outer -> normal -> lilypad (coffee excluded).
        static constexpr int kPasses[4] = {
            static_cast<int>(CardLayer::Overlay),
            static_cast<int>(CardLayer::Overlay),
            static_cast<int>(CardLayer::Main),
            static_cast<int>(CardLayer::Base)};
        for (int pass = 0; pass < 4; ++pass) {
            const EntityId id = cell->cardLayers[static_cast<size_t>(kPasses[pass])];
            if (id == kInvalidEntityId) continue;
            CardBase* c = world.FindCard(id);
            if (eligible(c) && c->layer == static_cast<CardLayer>(kPasses[pass])) {
                return c;
            }
        }
        for (int l = 3; l >= 0; --l) {
            const EntityId id = cell->cardLayers[static_cast<size_t>(l)];
            if (id == kInvalidEntityId) continue;
            CardBase* c = world.FindCard(id);
            if (eligible(c)) return c;
        }
        return nullptr;
    }

    int row_ = 0;
    float damage_ = 50.0f;
    float speed_ = 14.0f;
};

// ============================================================================
// BOSS 3 sub-entity: elsa_mouse_skill_3_bullet (diagonal ice tornado)
// ============================================================================
class ElsaSkill3Bullet final : public EnemyBase {
public:
    void OnCreate(BattleWorld& world) override {
        EnemyBase::OnCreate(world);
        enemyId = "elsa_mouse_skill_3_bullet";
        hp = 1.0f;
        maxHp = 1.0f;
        moveSpeed = 0.0f;
        atk = 0.0f;
        ashProof = true;
        specialAsh = true;
        feature = TargetFeature::Air;
        spriteName = "spr_elsa_mouse_skill_3_bullet";
        colF_ = 7.0f;
        rowF_ = 0.0f;
        targetRow_ = 3.0f;
        moveDir_ = -1;
        if (g_pendingSnowSpawn.kind == 3) {
            colF_ = g_pendingSnowSpawn.colF;
            rowF_ = g_pendingSnowSpawn.rowF;
            targetRow_ = g_pendingSnowSpawn.elsaTargetRow;
            moveDir_ = g_pendingSnowSpawn.elsaMoveDir;
        }
        phase_ = 0; // 0=appear 1=move 2=disappear
        movePhase_ = 0;
        timer = 0;
        animTimer_ = 0;
        drawAlpha = 0.0f;
        verticalSpeed_ = 1.0f / 20.0f;
        diagColSpeed_ = 6.0f / kGridCellSizeX;
        diagRowSpeed_ = 3.0f / kGridCellSizeY;
        depth = -750.0f;
        x = kGridOffsetX + (colF_ + 0.5f) * kGridCellSizeX;
        y = kGridOffsetY + (rowF_ + 0.9f) * kGridCellSizeY;
        gridCol = static_cast<int>(std::floor(colF_));
        gridRow = static_cast<int>(std::floor(rowF_));
    }

    float OnTakeDamage(BattleWorld& /*world*/, float /*amount*/, DamageType /*type*/) override {
        return 0.0f;
    }

    void OnStep(BattleWorld& world) override {
        if (!alive || world.IsPaused()) return;
        x = kGridOffsetX + (colF_ + 0.5f) * kGridCellSizeX;
        y = kGridOffsetY + (rowF_ + 0.9f) * kGridCellSizeY;
        ++timer;
        ++animTimer_;
        if (animTimer_ >= 5) {
            animTimer_ = 0;
        }
        if (phase_ == 0) {
            drawAlpha += 0.1f;
            if (drawAlpha >= 1.0f) {
                drawAlpha = 1.0f;
                phase_ = 1;
            }
        } else if (phase_ == 1) {
            if (movePhase_ == 0) {
                float rowDir = (targetRow_ - rowF_);
                rowDir = (rowDir > 0.0f) ? 1.0f : ((rowDir < 0.0f) ? -1.0f : 1.0f);
                rowF_ += rowDir * verticalSpeed_;
                if ((targetRow_ - rowF_) * rowDir <= 0.0f) {
                    rowF_ = targetRow_;
                    movePhase_ = 1;
                }
            } else {
                colF_ -= diagColSpeed_;
                rowF_ += static_cast<float>(moveDir_) * diagRowSpeed_;
            }
            const int gc = static_cast<int>(std::floor(colF_));
            const int gr = static_cast<int>(std::floor(rowF_));
            if (gc >= 0 && gc < world.GetCols() && gr >= 0 && gr < world.GetRows()) {
                DestroyCardsInCell(world, gc, gr, false, true);
            }
            if (gc < 0 || gc >= world.GetCols() || gr < 0 || gr >= world.GetRows()) {
                phase_ = 2;
            }
        } else {
            drawAlpha -= 0.05f;
            if (drawAlpha <= 0.0f) {
                drawAlpha = 0.0f;
                alive = false;
                return;
            }
        }
        x = kGridOffsetX + (colF_ + 0.5f) * kGridCellSizeX;
        y = kGridOffsetY + (rowF_ + 0.9f) * kGridCellSizeY;
        gridCol = static_cast<int>(std::floor(colF_));
        gridRow = static_cast<int>(std::floor(rowF_));
    }

private:
    float colF_ = 7.0f;
    float rowF_ = 0.0f;
    float targetRow_ = 3.0f;
    int moveDir_ = -1;
    int phase_ = 0;
    int movePhase_ = 0;
    int animTimer_ = 0;
    float verticalSpeed_ = 0.05f;
    float diagColSpeed_ = 0.056f;
    float diagRowSpeed_ = 0.0258f;
};

} // namespace

// Static factory registrations.
FVM_REGISTER_ENEMY("snow_normal_mouse", SnowNormalMouse);
FVM_REGISTER_ENEMY("snow_football_fan_mouse", SnowFootballFanMouse);
FVM_REGISTER_ENEMY("skiing_mouse", SkiingMouse);
FVM_REGISTER_ENEMY("snow_balloon_mouse", SnowBalloonMouse);
FVM_REGISTER_ENEMY("ice_cart_mouse", IceCartMouse);
FVM_REGISTER_ENEMY("snowball_mouse", SnowballMouse);
FVM_REGISTER_ENEMY("snow_giant_mouse", SnowGiantMouse);
FVM_REGISTER_ENEMY("seal_mouse", SealMouse);
FVM_REGISTER_ENEMY("snow_balloon_mouse_bullet", SnowBalloonMouseBullet);
FVM_REGISTER_ENEMY("snowball_mouse_ball", SnowballMouseBall);
FVM_REGISTER_ENEMY("snow_giant_mouse_grave", SnowGiantMouseGrave);
FVM_REGISTER_ENEMY("olaf_mouse", OlafMouseBoss);
FVM_REGISTER_ENEMY("ice_giant_mouse", IceGiantMouseBoss);
FVM_REGISTER_ENEMY("ice_giant_mouse_ice_spike", IceGiantIceSpike);
FVM_REGISTER_ENEMY("ice_giant_mouse_ice_barrier", IceGiantIceBarrier);
FVM_REGISTER_ENEMY("ice_giant_mouse_snow_devil", IceGiantSnowDevil);
FVM_REGISTER_ENEMY("elsa_mouse", ElsaMouseBoss);
FVM_REGISTER_ENEMY("elsa_mouse_skill_1_bullet", ElsaSkill1Bullet);
FVM_REGISTER_ENEMY("elsa_mouse_skill_2_bullet", ElsaSkill2Bullet);
FVM_REGISTER_ENEMY("elsa_mouse_skill_3_bullet", ElsaSkill3Bullet);
FVM_REGISTER_BULLET("ice_cart_mouse_bullet", IceCartBullet);

void RegisterSnowEnemies() {
    auto& reg = BehaviorRegistry::Instance();
    reg.RegisterEnemy("snow_normal_mouse", []() { return std::make_unique<SnowNormalMouse>(); });
    reg.RegisterEnemy("snow_football_fan_mouse",
                      []() { return std::make_unique<SnowFootballFanMouse>(); });
    reg.RegisterEnemy("skiing_mouse", []() { return std::make_unique<SkiingMouse>(); });
    reg.RegisterEnemy("snow_balloon_mouse",
                      []() { return std::make_unique<SnowBalloonMouse>(); });
    reg.RegisterEnemy("ice_cart_mouse", []() { return std::make_unique<IceCartMouse>(); });
    reg.RegisterEnemy("snowball_mouse", []() { return std::make_unique<SnowballMouse>(); });
    reg.RegisterEnemy("snow_giant_mouse", []() { return std::make_unique<SnowGiantMouse>(); });
    reg.RegisterEnemy("seal_mouse", []() { return std::make_unique<SealMouse>(); });
    reg.RegisterEnemy("snow_balloon_mouse_bullet",
                      []() { return std::make_unique<SnowBalloonMouseBullet>(); });
    reg.RegisterEnemy("snowball_mouse_ball",
                      []() { return std::make_unique<SnowballMouseBall>(); });
    reg.RegisterEnemy("snow_giant_mouse_grave",
                      []() { return std::make_unique<SnowGiantMouseGrave>(); });
    reg.RegisterEnemy("olaf_mouse", []() { return std::make_unique<OlafMouseBoss>(); });
    reg.RegisterEnemy("ice_giant_mouse", []() { return std::make_unique<IceGiantMouseBoss>(); });
    reg.RegisterEnemy("ice_giant_mouse_ice_spike",
                      []() { return std::make_unique<IceGiantIceSpike>(); });
    reg.RegisterEnemy("ice_giant_mouse_ice_barrier",
                      []() { return std::make_unique<IceGiantIceBarrier>(); });
    reg.RegisterEnemy("ice_giant_mouse_snow_devil",
                      []() { return std::make_unique<IceGiantSnowDevil>(); });
    reg.RegisterEnemy("elsa_mouse", []() { return std::make_unique<ElsaMouseBoss>(); });
    reg.RegisterEnemy("elsa_mouse_skill_1_bullet",
                      []() { return std::make_unique<ElsaSkill1Bullet>(); });
    reg.RegisterEnemy("elsa_mouse_skill_2_bullet",
                      []() { return std::make_unique<ElsaSkill2Bullet>(); });
    reg.RegisterEnemy("elsa_mouse_skill_3_bullet",
                      []() { return std::make_unique<ElsaSkill3Bullet>(); });
    reg.RegisterBullet("ice_cart_mouse_bullet",
                       []() { return std::make_unique<IceCartBullet>(); });
}

} // namespace fvm
