#include "game/core/EntityBase.h"

#include "game/core/BattleWorld.h"

#include <algorithm>
#include <cmath>
#include <unordered_map>

// Phase 2 frozen implementation of the entity base classes, ported 1:1 from
// FVM-Reborn obj_card_parent / obj_enemy_parent / obj_bullet_parent.
// -fno-exceptions compatible (exception-free).

namespace fvm {

namespace {

std::unordered_map<EntityId, int> g_seaSaltShieldTimers;

constexpr float kFlashDecay = 10.0f;
constexpr float kHitFlash = 150.0f;
constexpr int kIceDuration = 600; // 10s chill @ 60Hz
// Horizontal half-extent used for bullet <-> enemy overlap tests.
constexpr float kBulletHitRadius = 48.0f;

int ClampInt(int v, int lo, int hi) {
    return v < lo ? lo : (v > hi ? hi : v);
}

} // namespace

// ---------------------------------------------------------------------------
// Sea salt shield table (obj_card_parent sea_salt_shield_timer, without
// touching the frozen EntityBase.h ABI).
// ---------------------------------------------------------------------------

void GrantSeaSaltShield(EntityId cardEntityId, int durationFrames) {
    if (durationFrames <= 0) {
        return;
    }
    auto it = g_seaSaltShieldTimers.find(cardEntityId);
    if (it == g_seaSaltShieldTimers.end()) {
        g_seaSaltShieldTimers.emplace(cardEntityId, durationFrames);
    } else {
        it->second = std::max(it->second, durationFrames);
    }
}

int GetSeaSaltShieldRemaining(EntityId cardEntityId) {
    auto it = g_seaSaltShieldTimers.find(cardEntityId);
    return it == g_seaSaltShieldTimers.end() ? 0 : it->second;
}

void ClearAllSeaSaltShields() {
    g_seaSaltShieldTimers.clear();
}

// ---------------------------------------------------------------------------
// CardBase  (obj_card_parent)
// ---------------------------------------------------------------------------

void CardBase::OnCreate(BattleWorld& world) {
    (void)world;
    if (originCycle <= 0) {
        originCycle = cycle;
    }
    state = CardState::Idle;
    timer = 0;
    attackTimer = 0;
}

void CardBase::OnStep(BattleWorld& world) {
    if (world.IsPaused()) {
        return;
    }

    // Sea salt shield runs strictly before iceTimer/frozenTimer countdowns and
    // keeps affected cards immune to freeze / slowdown / petrification.
    auto shieldIt = g_seaSaltShieldTimers.find(id);
    if (shieldIt != g_seaSaltShieldTimers.end() && shieldIt->second > 0) {
        --shieldIt->second;
        iceTimer = 0;
        isSlowdown = false;
        frozenTimer = 0;
        isFrozen = false;
        medusaStatueTimer = 0;
        isMedusaStatue = false;
        if (shieldIt->second <= 0) {
            g_seaSaltShieldTimers.erase(shieldIt);
        }
    }

    // Status ailment countdowns (obj_card_parent/Step_0).
    if (iceTimer > 0) {
        --iceTimer;
        isSlowdown = true;
    } else {
        isSlowdown = false;
    }
    if (frozenTimer > 0) {
        --frozenTimer;
        isFrozen = true;
    } else {
        isFrozen = false;
    }
    if (medusaStatueTimer > 0) {
        --medusaStatueTimer;
        if (medusaStatueTimer <= 0) {
            isMedusaStatue = false;
        }
    }

    if (hp <= 0.0f) {
        alive = false;
        return;
    }

    if (flashValue > 0.0f) {
        flashValue = std::max(0.0f, flashValue - kFlashDecay);
    }

    if (awakeBuffTimer > 0) {
        --awakeBuffTimer;
        if (state == CardState::Sleep) {
            state = CardState::Idle;
        }
    }

    // Keep grid coordinates in sync with world position (clamped to the board).
    const GridCoord gc = world.WorldToGrid(x, y);
    gridCol = ClampInt(gc.col, 0, world.GetCols() - 1);
    gridRow = ClampInt(gc.row, 0, world.GetRows() - 1);

    // Frozen / petrified / asleep cards do not act.
    if (isFrozen || isMedusaStatue || state == CardState::Sleep) {
        return;
    }

    // Chill doubles the production / attack period.
    cycle = isSlowdown ? originCycle * 2 : originCycle;
    if (cycle <= 0) {
        return;
    }

    ++attackTimer;
    if (attackTimer >= cycle) {
        attackTimer = 0;
        state = CardState::Attack;
        OnAttack(world);
        if (alive && state == CardState::Attack) {
            state = CardState::Idle;
        }
    }
}

void CardBase::OnDamaged(BattleWorld& world, float damage) {
    (void)world;
    if (invincible || !alive) {
        return;
    }
    hp -= damage;
    flashValue = kHitFlash;
    if (hp <= 0.0f) {
        hp = 0.0f;
        alive = false;
    }
}

void CardBase::OnDraw(IRenderBackend& renderer) const {
    SpriteDrawCmd cmd;
    cmd.x = x;
    cmd.y = y;
    cmd.w = kGridCellSizeX * 0.8f;
    cmd.h = kGridCellSizeY * 0.8f;
    cmd.originX = 0.5f;
    cmd.originY = 0.5f;
    cmd.depth = depth;
    cmd.color = ColorRGBA::FromU32(0x7EC850FFu); // green placeholder
    if (flashValue > 0.0f) {
        cmd.shader = ShaderMode::HitEffect;
        cmd.param0 = std::min(1.0f, flashValue / kHitFlash);
    }
    renderer.Submit(cmd);
}

// ---------------------------------------------------------------------------
// EnemyBase  (obj_enemy_parent)
// ---------------------------------------------------------------------------

void EnemyBase::OnCreate(BattleWorld& world) {
    (void)world;
    state = EnemyState::Normal;
    timer = 0;
    attackTimer = 0;
}

void EnemyBase::OnStep(BattleWorld& world) {
    if (world.IsPaused()) {
        return;
    }

    // Track grid cell from world position (may be off-board to the right).
    const GridCoord gc = world.WorldToGrid(x, y);
    gridCol = gc.col;
    gridRow = gc.row;

    if (iceTimer > 0) {
        --iceTimer;
        isSlowdown = true;
    } else {
        isSlowdown = false;
    }
    if (frozenTimer > 0) {
        --frozenTimer;
        isFrozen = true;
    } else {
        isFrozen = false;
    }
    if (scareTimer > 0) {
        --scareTimer;
        isScare = true;
    } else {
        isScare = false;
    }
    if (stunTimer > 0) {
        --stunTimer;
        isStun = true;
    } else {
        isStun = false;
    }
    if (flashValue > 0.0f) {
        flashValue = std::max(0.0f, flashValue - kFlashDecay);
    }

    if (hp <= 0.0f) {
        // Death is finalized (OnDie + removal) by BattleWorld::CleanupDeadEntities.
        frozenTimer = 0;
        scareTimer = 0;
        stunTimer = 0;
        state = EnemyState::Dead;
        targetCardId = kInvalidEntityId;
        return;
    }

    const float currentMoveSpeed = isSlowdown ? moveSpeed * 0.5f : moveSpeed;
    const int currentAtkCycle = isSlowdown ? atkCycle * 2 : atkCycle;

    if (isFrozen || isScare || isStun) {
        return;
    }

    ++timer;

    // Find the frontmost card ahead within biting range on the same row.
    auto findTarget = [&]() -> CardBase* {
        CardBase* best = nullptr;
        for (const auto& c : world.GetCards()) {
            if (!c->alive || c->hp <= 0.0f) {
                continue;
            }
            if (c->gridRow != gridRow) {
                continue;
            }
            // Floating (coffee) layer cards are never bitten/eaten.
            if (c->layer == CardLayer::Floating) {
                continue;
            }
            // Ordinary mice walk over dwarf traps; only giant enemies attack them.
            if (!giantType && c->shapeFeature == "dwarf") {
                continue;
            }
            const float dx = x - c->x; // >0 -> card is ahead (to the left)
            if (dx > 0.0f && dx <= attackRange) {
                if (best == nullptr || c->x > best->x ||
                    (c->x == best->x && c->layer > best->layer)) {
                    best = c.get();
                }
            }
        }
        return best;
    };

    if (state == EnemyState::Normal) {
        x -= currentMoveSpeed * moveSpeedModify;
        CardBase* target = findTarget();
        if (target != nullptr) {
            state = EnemyState::Attack;
            targetCardId = target->id;
            attackTimer = 0;
            timer = 0;
        }
    } else if (state == EnemyState::Attack) {
        CardBase* target = world.FindCard(targetCardId);
        if (target == nullptr || !target->alive || target->hp <= 0.0f) {
            target = findTarget();
            if (target == nullptr) {
                state = EnemyState::Normal;
                targetCardId = kInvalidEntityId;
                attackTimer = 0;
                timer = 0;
                return;
            }
            targetCardId = target->id;
        }
        ++attackTimer;
        if (attackTimer >= currentAtkCycle) {
            attackTimer = 0;
            if (target != nullptr && !target->invincible) {
                target->OnDamaged(world, atk);
            }
        }
    }
}

float EnemyBase::OnTakeDamage(BattleWorld& world, float amount, DamageType type) {
    (void)world;
    if (!alive || hp <= 0.0f || amount <= 0.0f) {
        return 0.0f;
    }
    flashValue = kHitFlash;

    float remaining = amount;
    float dealt = 0.0f;

    switch (type) {
        case DamageType::Normal:
            // Front shield absorbs first, overflow to helmet, then to hp.
            if (shieldHp > 0.0f) {
                const float absorbed = std::min(shieldHp, remaining);
                shieldHp -= absorbed;
                remaining -= absorbed;
                dealt += absorbed;
            }
            if (remaining > 0.0f && helmetHp > 0.0f) {
                const float absorbed = std::min(helmetHp, remaining);
                helmetHp -= absorbed;
                remaining -= absorbed;
                dealt += absorbed;
            }
            if (remaining > 0.0f) {
                hp -= remaining;
                dealt += remaining;
                remaining = 0.0f;
            }
            break;

        case DamageType::Lobbed:
        case DamageType::Pierce:
            // Bypass the front shield; helmet still absorbs, then hp.
            if (helmetHp > 0.0f) {
                const float absorbed = std::min(helmetHp, remaining);
                helmetHp -= absorbed;
                remaining -= absorbed;
                dealt += absorbed;
            }
            if (remaining > 0.0f) {
                hp -= remaining;
                dealt += remaining;
                remaining = 0.0f;
            }
            break;

        case DamageType::TrueDamage:
            // Ignores shields and armor entirely.
            hp -= amount;
            dealt = amount;
            break;

        case DamageType::Fire:
            // Burns / thaws ice, bypasses the front shield.
            iceTimer = 0;
            isSlowdown = false;
            frozenTimer = 0;
            isFrozen = false;
            hp -= amount;
            dealt = amount;
            break;

        case DamageType::Ice:
            // Landlady-style front shield intercepts the chill entirely.
            if (shieldHp > 0.0f) {
                return 0.0f;
            }
            iceTimer = kIceDuration;
            isSlowdown = true;
            hp -= amount;
            dealt = amount;
            break;

        case DamageType::Ash:
            if (ashProof) {
                return 0.0f;
            }
            hp -= amount;
            dealt = amount;
            break;
    }

    if (hp <= 0.0f) {
        hp = 0.0f;
    }
    return dealt;
}

void EnemyBase::OnDraw(IRenderBackend& renderer) const {
    SpriteDrawCmd cmd;
    cmd.x = x;
    cmd.y = y;
    cmd.w = kGridCellSizeX * 0.7f;
    cmd.h = kGridCellSizeY * 0.8f;
    cmd.originX = 0.5f;
    cmd.originY = 0.5f;
    cmd.depth = depth;
    cmd.color = ColorRGBA::FromU32(0xB0B0B8FFu); // grey placeholder
    if (isFrozen) {
        cmd.color = ColorRGBA::FromU32(0x7FD4FFFFu);
    } else if (isSlowdown) {
        cmd.color = ColorRGBA::FromU32(0x9FBFE8FFu);
    }
    if (flashValue > 0.0f) {
        cmd.shader = ShaderMode::HitEffect;
        cmd.param0 = std::min(1.0f, flashValue / kHitFlash);
    }
    renderer.Submit(cmd);
}

// ---------------------------------------------------------------------------
// BulletBase  (obj_bullet_parent)
// ---------------------------------------------------------------------------

void BulletBase::OnStep(BattleWorld& world) {
    if (world.IsPaused()) {
        return;
    }
    ++timer;

    OnUpdateMovement(world);

    if (collidesEnemy) {
        EnemyBase* hit = nullptr;
        for (const auto& e : world.GetEnemies()) {
            if (!e->alive || e->hp <= 0.0f) {
                continue;
            }
            if (e->gridRow != row) {
                continue;
            }
            if (targetType != TargetFeature::Air && e->feature == TargetFeature::Air) {
                continue;
            }
            if (std::fabs(x - e->x) <= kBulletHitRadius) {
                // Leftmost overlapping enemy is struck first.
                if (hit == nullptr || e->x < hit->x) {
                    hit = e.get();
                }
            }
        }
        if (hit != nullptr) {
            OnHitEnemy(world, *hit);
        }
    }

    if (IsOutOfBounds()) {
        alive = false;
    }
}

void BulletBase::OnUpdateMovement(BattleWorld& world) {
    (void)world;
    x += vx;
    y += vy;
}

void BulletBase::OnHitEnemy(BattleWorld& world, EnemyBase& enemy) {
    enemy.OnTakeDamage(world, damage, damageType);
    alive = false; // default: destroy on hit (pierce subclasses may override)
}

bool BulletBase::IsOutOfBounds() const {
    return x > 2200.0f || y > 1200.0f || x < 0.0f || y < 0.0f;
}

void BulletBase::OnDraw(IRenderBackend& renderer) const {
    SpriteDrawCmd cmd;
    cmd.x = x;
    cmd.y = y;
    cmd.w = 28.0f;
    cmd.h = 28.0f;
    cmd.originX = 0.5f;
    cmd.originY = 0.5f;
    cmd.depth = depth;
    cmd.color = ColorRGBA::FromU32(0xFFE066FFu);
    if (damageType == DamageType::Ice) {
        cmd.color = ColorRGBA::FromU32(0x8FE0FFFFu);
    } else if (damageType == DamageType::Fire) {
        cmd.color = ColorRGBA::FromU32(0xFF8A3DFFu);
    }
    renderer.Submit(cmd);
}

} // namespace fvm