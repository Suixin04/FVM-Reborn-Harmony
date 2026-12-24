#include "game/systems/BattlePlayerSystem.h"

#include "game/core/BattleEventBus.h"
#include "game/core/BehaviorRegistry.h"

#include <algorithm>
#include <cmath>
#include <string>
#include <utility>

namespace fvm {

namespace {

constexpr float kPlayerBaseHp = 600.0f;
constexpr int kActiveGemAnchorX = 390;
constexpr int kActiveGemAnchorY = 213;
constexpr int kActiveGemStepY = 80;
constexpr int kBannerLifetimeFrames = 102;
constexpr float kBubbleRangeCells = 3.75f;
constexpr float kIceEggRadius = 200.0f;
constexpr float kIceEggSplashRatio = 0.50f;
constexpr int kFreezeDurationFrames = 8 * 60;
constexpr int kFreezeSlowDurationFrames = 20 * 60;
constexpr int kSlowdownAuraFrames = 4 * 60;
constexpr float kGuardHealPerSecond = 10.0f;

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

// Unified upstream `bomb_hit_enemy` settlement (see Phase4CardsA/DeliciousCards).
bool BombHitEnemy(BattleWorld& world, EnemyBase& e, float dmg,
                  bool ignoreImmune = false,
                  const char* ashVfx = "spr_mouse_ash_death") {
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
        return true;
    }
    if (ashVfx != nullptr && ashVfx[0] != '\0') {
        BattleEventBus::Instance().EmitVfx(ashVfx, e.x, e.y - 12.0f, 1.6f, 24);
    }
    e.hp = 0.0f;
    return false;
}

int PickInt(const std::vector<int>& vec, int idx, int fallback) {
    if (vec.empty()) return fallback;
    int i = idx;
    if (i < 0) i = 0;
    const int last = static_cast<int>(vec.size()) - 1;
    if (i > last) i = last;
    return vec[static_cast<size_t>(i)];
}

float PickFloat(const std::vector<float>& vec, int idx, float fallback) {
    if (vec.empty()) return fallback;
    int i = idx;
    if (i < 0) i = 0;
    const int last = static_cast<int>(vec.size()) - 1;
    if (i > last) i = last;
    return vec[static_cast<size_t>(i)];
}

int GemCooldownFrames(const GemDef& def, int level) {
    const float seconds = PickFloat(def.cooldown, level, 0.0f);
    const int frames = static_cast<int>(std::lround(seconds * 60.0f));
    return frames > 0 ? frames : 0;
}

bool IsActiveGemId(const std::string& id) {
    return id == "laser_gem" || id == "bomb_gem" || id == "cateye_gem" ||
           id == "freeze_gem" || id == "starlight_gem" || id == "holy_gem";
}

bool IsBrazierCardId(const std::string& id) {
    return id == "brazier" || id == "brazier_taurus";
}

float BrazierIgniteMultiplier(const CardBase& brazier) {
    return brazier.atk > 0.0f ? brazier.atk : 2.0f;
}

// Matches upstream obj_laser_gem / obj_cateye_gem / obj_freeze_gem row coverage.
void ComputeGemRowSpan(int centerRow, int rows, int range, int& outStart, int& outCount) {
    outStart = 0;
    outCount = 0;
    if (rows <= 0) return;
    const int r = range < 1 ? 1 : range;
    const int real = r - 1;
    const int up = real / 2;
    const int down = (real + 1) / 2;
    const int hi = std::max(0, rows - 1 - down);
    int start = centerRow - up;
    if (start < 0) start = 0;
    if (start > hi) start = hi;
    int count = up + down + 1;
    if (start + count > rows) count = rows - start;
    if (count < 1) count = 1;
    outStart = start;
    outCount = count;
}

int HotkeyToGemIndex(int32_t keyCode) {
    // HarmonyOS native_xcomponent key codes: C=2019, X=2040, Z=2042
    // plus ASCII lowercase/uppercase for headless tests.
    if (keyCode == 2042 || keyCode == 122 || keyCode == 90) return 0; // Z
    if (keyCode == 2040 || keyCode == 120 || keyCode == 88) return 1; // X
    if (keyCode == 2019 || keyCode == 99 || keyCode == 67) return 2;  // C
    return -1;
}

// ==================== Player Card ====================

class PlayerCard final : public CardBase {
public:
    int hurtTime = 0;

    void OnCreate(BattleWorld& /*world*/) override {
        cardId = "player";
        name = "主角";
        if (maxHp < kPlayerBaseHp) {
            hp = kPlayerBaseHp;
            maxHp = kPlayerBaseHp;
        }
        canShovelRemove = false;
        shapeFeature = "amphi";
        invincible = false;
        layer = CardLayer::Main;
        cycle = 78;
        originCycle = 78;
        state = CardState::Idle;
        hurtTime = 0;
        if (spriteName.empty()) spriteName = "spr_player_character";
    }

    void OnStep(BattleWorld& world) override {
        if (world.IsPaused()) return;
        if (hp <= 0.0f) {
            hp = 0.0f;
            alive = false;
            TriggerDefeat(world);
            return;
        }
        if (flashValue > 0.0f) {
            flashValue = std::max(0.0f, flashValue - 10.0f);
        }
        if (hurtTime > 0) {
            --hurtTime;
        }
        if (hurtTime <= 0 && hp < maxHp) {
            hp = std::min(maxHp, hp + 1.0f);
        }
    }

    void OnDamaged(BattleWorld& world, float damage) override {
        if (invincible || !alive) return;
        hp -= damage;
        flashValue = 150.0f;
        hurtTime = 600;
        if (hp <= 0.0f) {
            hp = 0.0f;
            alive = false;
            TriggerDefeat(world);
        }
    }

    void OnDraw(IRenderBackend& renderer) const override {
        SpriteDrawCmd cmd{};
        cmd.x = x;
        cmd.y = y;
        cmd.w = kGridCellSizeX * 0.8f;
        cmd.h = kGridCellSizeY * 0.8f;
        cmd.originX = 0.5f;
        cmd.originY = 0.5f;
        cmd.depth = depth;
        cmd.color = ColorRGBA::FromU32(0x8FB8FFFFu);
        if (flashValue > 0.0f) {
            cmd.shader = ShaderMode::HitEffect;
            cmd.param0 = std::min(1.0f, flashValue / 150.0f);
        }
        renderer.Submit(cmd);
    }

private:
    void TriggerDefeat(BattleWorld& world) {
        if (defeatEmitted_) return;
        defeatEmitted_ = true;
        world.ForceDefeat();
        BattleEventBus::Instance().EmitSfx("snd_lose", 1.0f);
    }

    bool defeatEmitted_ = false;
};

// ==================== Weapon Bullets ====================

class PlayerStraightBullet : public BulletBase {
public:
    void OnCreate(BattleWorld& /*world*/) override {
        if (spriteName.empty()) spriteName = "spr_xiaolongbao_bullet";
        moveSpeed = 8.0f;
        vx = 8.0f;
        vy = 0.0f;
        collidesEnemy = true;
        collidesBrazier = true;
    }

    void OnStep(BattleWorld& world) override {
        if (world.IsPaused()) return;
        if (collidesBrazier && burnt < maxBurn) {
            const GridCoord gc = world.WorldToGrid(x, y);
            if (gc.valid && gc.row == row) {
                for (const auto& up : world.GetCards()) {
                    const CardBase* c = up.get();
                    if (!c || !c->alive || !IsBrazierCardId(c->cardId) ||
                        c->gridRow != row || c->gridCol != gc.col) {
                        continue;
                    }
                    if (!brazierVisited.insert(c->id).second) continue;
                    ++burnt;
                    spriteName = "spr_fire_bullet";
                    damageType = DamageType::Fire;
                    damage *= BrazierIgniteMultiplier(*c);
                    BattleEventBus::Instance().EmitSfx("snd_bullet_burnt", 0.65f);
                    break;
                }
            }
        }
        BulletBase::OnStep(world);
    }
};

class PlayerIceBullet final : public PlayerStraightBullet {
public:
    void OnCreate(BattleWorld& world) override {
        PlayerStraightBullet::OnCreate(world);
        spriteName = "spr_icegun_bullet";
        damageType = DamageType::Ice;
        maxBurn = 2;
        burnDamageLevel = 2;
        collidesBrazier = true;
        collidesEnemy = true;
    }

    void OnStep(BattleWorld& world) override {
        if (world.IsPaused()) return;
        if (burnt < maxBurn) {
            const GridCoord gc = world.WorldToGrid(x, y);
            if (gc.valid && gc.row == row) {
                for (const auto& up : world.GetCards()) {
                    const CardBase* c = up.get();
                    if (!c || !c->alive || !IsBrazierCardId(c->cardId) ||
                        c->gridRow != row || c->gridCol != gc.col) {
                        continue;
                    }
                    if (!brazierVisited.insert(c->id).second) continue;
                    ++burnt;
                    if (burnt == 1) {
                        spriteName = "spr_xiaolongbao_bullet";
                        damageType = DamageType::Normal;
                    } else {
                        spriteName = "spr_fire_bullet";
                        damageType = DamageType::Fire;
                        damage *= BrazierIgniteMultiplier(*c);
                    }
                    BattleEventBus::Instance().EmitSfx("snd_bullet_burnt", 0.65f);
                    break;
                }
            }
        }
        BulletBase::OnStep(world);
    }

    void OnHitEnemy(BattleWorld& world, EnemyBase& enemy) override {
        if (burnt == 0) {
            enemy.OnTakeDamage(world, damage, DamageType::Ice);
        } else if (burnt == 1) {
            enemy.OnTakeDamage(world, damage, DamageType::Normal);
        } else {
            enemy.OnTakeDamage(world, damage, DamageType::Fire);
        }
        alive = false;
    }
};

class PlayerCatBullet final : public BulletBase {
public:
    void OnCreate(BattleWorld& /*world*/) override {
        spriteName = "spr_catgun_bullet";
        damage = 0.0f;
        damageType = DamageType::Normal;
        moveSpeed = 8.0f;
        vx = 8.0f;
        vy = 0.0f;
        collidesEnemy = true;
    }

    void OnHitEnemy(BattleWorld& world, EnemyBase& enemy) override {
        enemy.scareTimer = 30;
        enemy.isScare = true;

        const int rows = world.GetRows();
        const int cols = world.GetCols();
        const int curRow = enemy.gridRow;
        int targetRow = curRow;
        if (rows > 1 && cols > 0) {
            GridCoord gc = world.WorldToGrid(enemy.x, enemy.y);
            int col = gc.col;
            if (col < 0) col = 0;
            if (col >= cols) col = cols - 1;
            const GridCell* curCell = world.GetCell(col, curRow);
            const bool curWater = curCell && curCell->terrain == TerrainType::Water;
            auto rowCompatible = [&](int r) {
                if (r < 0 || r >= rows) return false;
                const GridCell* c = world.GetCell(col, r);
                if (!c) return false;
                const bool water = c->terrain == TerrainType::Water;
                return water == curWater;
            };
            const bool upOk = rowCompatible(curRow - 1);
            const bool downOk = rowCompatible(curRow + 1);
            if (upOk && downOk) {
                targetRow = (world.NextRandomInt(0, 1) == 0) ? (curRow - 1) : (curRow + 1);
            } else if (upOk) {
                targetRow = curRow - 1;
            } else if (downOk) {
                targetRow = curRow + 1;
            }
        }
        if (targetRow != curRow) {
            enemy.gridRow = targetRow;
            enemy.y = world.GridToWorld(0, targetRow).y;
        }
        alive = false;
    }
};

class PlayerWaterPipeBullet final : public BulletBase {
public:
    int targetRow = -1;
    float targetY = 0.0f;

    void OnCreate(BattleWorld& /*world*/) override {
        spriteName = "spr_waterpipe_bullet";
        moveSpeed = 8.0f;
        vx = 8.0f;
        vy = 0.0f;
        collidesEnemy = true;
    }

    void OnUpdateMovement(BattleWorld& /*world*/) override {
        x += moveSpeed;
        if (targetRow >= 0) {
            y += (targetY - y) * 0.15f;
            if (std::fabs(y - targetY) < 30.0f) {
                row = targetRow;
            }
        }
    }
};

class PlayerBubbleBullet final : public BulletBase {
public:
    float startX = 0.0f;
    float rangePx = kBubbleRangeCells * kGridCellSizeX;

    void OnCreate(BattleWorld& /*world*/) override {
        spriteName = "spr_coffeepot_bullet";
        moveSpeed = 0.0f;
        vx = 0.0f;
        vy = 0.0f;
        damageType = DamageType::Pierce;
        collidesEnemy = false;
        startX = x;
    }

    void OnStep(BattleWorld& world) override {
        if (world.IsPaused()) return;
        ++timer;
        if (timer == 2) {
            for (const auto& up : world.GetEnemies()) {
                EnemyBase* e = up.get();
                if (!e || !e->alive || e->hp <= 0.0f || e->gridRow != row) continue;
                if (e->x < startX - 20.0f || e->x > startX + rangePx) continue;
                if (!hitIds_.insert(e->id).second) continue;
                e->OnTakeDamage(world, damage, DamageType::Pierce);
            }
        }
        if (timer >= 24) {
            alive = false;
        }
    }

private:
    std::unordered_set<EntityId> hitIds_;
};

class PlayerIceEggBullet final : public BulletBase {
public:
    float startX = 0.0f;
    float startY = 0.0f;
    float targetX = 0.0f;
    float targetY = 0.0f;
    float flightFrames = 45.0f;
    float elapsed = 0.0f;

    void OnCreate(BattleWorld& /*world*/) override {
        spriteName = "spr_iceeggboilerpult_bullet";
        damageType = DamageType::Ice;
        collidesEnemy = false;
        targetType = TargetFeature::Land;
        moveSpeed = 0.0f;
        vx = 0.0f;
        vy = 0.0f;
    }

    void Init(float sx, float sy, float tx, float ty, float frames) {
        startX = sx;
        startY = sy;
        targetX = tx;
        targetY = ty;
        flightFrames = std::max(1.0f, frames);
        elapsed = 0.0f;
        x = sx;
        y = sy;
    }

    void OnStep(BattleWorld& world) override {
        if (world.IsPaused()) return;
        ++timer;
        elapsed += 1.0f;
        const float u = std::min(1.0f, elapsed / flightFrames);
        x = startX + (targetX - startX) * u;
        y = startY + (targetY - startY) * u - 4.0f * 140.0f * u * (1.0f - u);
        if (u > 0.5f) {
            for (const auto& up : world.GetEnemies()) {
                EnemyBase* e = up.get();
                if (!e || !e->alive || e->hp <= 0.0f) continue;
                if (e->gridRow != row) continue;
                if (std::fabs(e->x - x) <= 48.0f) {
                    Explode(world, e->x, e->y, e->id);
                    return;
                }
            }
        }
        if (elapsed >= flightFrames) {
            Explode(world, targetX, targetY, kInvalidEntityId);
            return;
        }
        if (IsOutOfBounds()) alive = false;
    }

private:
    void Explode(BattleWorld& world, float ex, float ey, EntityId hitId) {
        if (!alive) return;
        EntityId primaryId = hitId;
        if (primaryId == kInvalidEntityId) {
            float best = 90.0f;
            for (const auto& up : world.GetEnemies()) {
                const EnemyBase* e = up.get();
                if (!e || !e->alive || e->hp <= 0.0f || e->gridRow != row) continue;
                const float d = std::hypot(e->x - ex, e->y - ey);
                if (d < best) {
                    best = d;
                    primaryId = e->id;
                }
            }
        }
        for (const auto& up : world.GetEnemies()) {
            EnemyBase* e = up.get();
            if (!e || !e->alive || e->hp <= 0.0f) continue;
            if (e->gridRow < row - 1 || e->gridRow > row + 1) continue;
            const float d = std::hypot(e->x - ex, e->y - ey);
            const bool isPrimary = (e->id == primaryId);
            if (d >= kIceEggRadius && !isPrimary) continue;
            const float dmg = isPrimary ? damage : damage * kIceEggSplashRatio;
            e->OnTakeDamage(world, dmg, DamageType::Ice);
            if (e->shieldHp <= 0.0f && e->iceTimer < 600) {
                e->iceTimer = 600;
            }
        }
        BattleEventBus::Instance().EmitVfx("spr_iceeggboilerpult_bullet_effect", ex, ey, 1.8f, 20);
        BattleEventBus::Instance().EmitSfx("snd_egg_bullet", 0.6f);
        alive = false;
    }
};

class PlayerHomingDartBullet final : public BulletBase {
public:
    EntityId targetId = kInvalidEntityId;

    void OnCreate(BattleWorld& /*world*/) override {
        spriteName = "spr_dart_bullet";
        damageType = DamageType::Normal;
        collidesEnemy = false;
        targetType = TargetFeature::Air;
        moveSpeed = 10.0f;
        vx = 10.0f;
        vy = 0.0f;
    }

    void OnStep(BattleWorld& world) override {
        if (world.IsPaused()) return;
        ++timer;

        EnemyBase* target = world.FindEnemy(targetId);
        if (target && (!target->alive || target->hp <= 0.0f)) {
            target = nullptr;
        }

        EnemyBase* bestAir = nullptr;
        EnemyBase* bestAny = nullptr;
        for (const auto& up : world.GetEnemies()) {
            EnemyBase* e = up.get();
            if (!e || !e->alive || e->hp <= 0.0f || e->y <= 0.0f) continue;
            if (e->feature == TargetFeature::Air) {
                if (!bestAir || e->x < bestAir->x) bestAir = e;
            }
            if (!bestAny || e->x < bestAny->x ||
                (e->x == bestAny->x && e->hp > bestAny->hp)) {
                bestAny = e;
            }
        }
        if (bestAir) {
            target = bestAir;
        } else if (!target) {
            target = bestAny;
        } else if (bestAny && bestAny->x < target->x) {
            target = bestAny;
        }

        if (target) {
            targetId = target->id;
            const float tx = target->x;
            const float ty = target->y - 75.0f;
            const float dx = tx - x;
            const float dy = ty - y;
            const float len = std::sqrt(dx * dx + dy * dy);
            if (len <= 36.0f) {
                target->OnTakeDamage(world, damage, DamageType::Normal);
                BattleEventBus::Instance().EmitSfx("snd_hit2", 0.5f);
                alive = false;
                return;
            }
            const float step = std::min(moveSpeed, len);
            if (len > 0.001f) {
                x += dx / len * step;
                y += dy / len * step;
            }
            if (std::fabs(target->x - x) <= 44.0f &&
                std::fabs((target->y - 75.0f) - y) <= 50.0f) {
                target->OnTakeDamage(world, damage, DamageType::Normal);
                BattleEventBus::Instance().EmitSfx("snd_hit2", 0.5f);
                alive = false;
                return;
            }
        } else {
            targetId = kInvalidEntityId;
            x += moveSpeed;
        }
        if (timer > 600 || IsOutOfBounds()) {
            alive = false;
        }
    }
};

class PlayerHowitzerBullet final : public BulletBase {
public:
    float targetX = 0.0f;
    float targetY = 0.0f;
    int transformFlameValue = 0;
    int iceFrames = 0;

    void OnCreate(BattleWorld& /*world*/) override {
        spriteName = "spr_mightygun_bullet";
        collidesEnemy = false;
        moveSpeed = 20.0f;
        vx = 0.0f;
        vy = 20.0f;
    }

    void OnStep(BattleWorld& world) override {
        if (world.IsPaused()) return;
        ++timer;
        x = targetX;
        y += 20.0f;
        if (y < targetY) return;
        y = targetY;
        Explode(world);
    }

private:
    void Explode(BattleWorld& world) {
        const BombRect rects[1] = {BombRect{200.0f, 1}};
        for (const auto& up : world.GetEnemies()) {
            EnemyBase* e = up.get();
            if (!e || !e->alive || e->hp <= 0.0f) continue;
            if (!BombInBlast(*e, x, row, rects, 1)) continue;
            const bool stillAlive = BombHitEnemy(world, *e, damage, true);
            if (iceFrames > 0 && stillAlive && e->alive && e->hp > 0.0f) {
                if (e->iceTimer < iceFrames) e->iceTimer = iceFrames;
                e->isSlowdown = true;
            }
        }
        if (transformFlameValue > 0) {
            world.SpawnFlame(x, y, y + 25.0f, transformFlameValue);
        }
        BattleEventBus::Instance().EmitVfx("spr_coke_bomb_explode", x, y, 1.8f, 30);
        BattleEventBus::Instance().EmitSfx("snd_bullet_explode", 0.7f);
        alive = false;
    }
};

class PlayerRotatingWaterBullet final : public BulletBase {
public:
    void OnCreate(BattleWorld& /*world*/) override {
        spriteName = "spr_rotating_water_gun_bullet";
        collidesEnemy = false;
        moveSpeed = 0.0f;
        vx = 0.0f;
        vy = 0.0f;
    }

    void OnStep(BattleWorld& world) override {
        if (world.IsPaused()) return;
        ++timer;
        if (timer >= 30) {
            alive = false;
        }
    }
};

template <typename T>
T* SpawnTypedBullet(
    BattleWorld& world,
    const std::string& id,
    float x,
    float y,
    int row,
    float damage,
    DamageType type
) {
    const EntityId eid = world.SpawnBullet(id, x, y, row, damage, type);
    if (eid == kInvalidEntityId) return nullptr;
    for (const auto& up : world.GetBullets()) {
        if (up && up->id == eid) {
            return static_cast<T*>(up.get());
        }
    }
    return nullptr;
}

template <typename T>
void RegisterBulletClass(const char* id) {
    BehaviorRegistry::Instance().RegisterBullet(
        id, []() { return std::make_unique<T>(); });
}

void RegisterPlayerBehaviors() {
    BehaviorRegistry& reg = BehaviorRegistry::Instance();
    reg.RegisterCard("player", []() { return std::make_unique<PlayerCard>(); });

    RegisterBulletClass<PlayerStraightBullet>("obj_xiaolongbao_bullet");
    RegisterBulletClass<PlayerStraightBullet>("obj_stargun_bullet");
    RegisterBulletClass<PlayerStraightBullet>("obj_mightygun_bullet");
    RegisterBulletClass<PlayerStraightBullet>("long_bao_gun_bullet");
    RegisterBulletClass<PlayerStraightBullet>("star_gun_bullet");
    RegisterBulletClass<PlayerStraightBullet>("mighty_gun_bullet");

    RegisterBulletClass<PlayerIceBullet>("obj_icegun_bullet");
    RegisterBulletClass<PlayerIceBullet>("obj_icelongbao_bullet");
    RegisterBulletClass<PlayerIceBullet>("ice_gun_bullet");
    RegisterBulletClass<PlayerIceBullet>("ice_mighty_gun_bullet");

    RegisterBulletClass<PlayerCatBullet>("obj_catgun_bullet");
    RegisterBulletClass<PlayerCatBullet>("cat_gun_bullet");

    RegisterBulletClass<PlayerWaterPipeBullet>("obj_waterpipe_bullet");
    RegisterBulletClass<PlayerWaterPipeBullet>("steel_claw_gun_bullet");
    RegisterBulletClass<PlayerWaterPipeBullet>("double_water_gun_bullet");

    RegisterBulletClass<PlayerBubbleBullet>("obj_coffeepot_bullet");
    RegisterBulletClass<PlayerBubbleBullet>("bubble_gun_bullet");

    RegisterBulletClass<PlayerIceEggBullet>("obj_iceeggboilerpult_bullet");
    RegisterBulletClass<PlayerIceEggBullet>("ice_spoon_crossbow_bullet");
    RegisterBulletClass<PlayerIceEggBullet>("double_ice_crossbow_bullet");

    RegisterBulletClass<PlayerHomingDartBullet>("obj_takoyaki_bullet");
    RegisterBulletClass<PlayerHomingDartBullet>("obj_poseidon_dart_bullet");
    RegisterBulletClass<PlayerHomingDartBullet>("poseidon_dart_gun_bullet");

    RegisterBulletClass<PlayerHowitzerBullet>("obj_howitzer_bullet");
    RegisterBulletClass<PlayerHowitzerBullet>("howitzer_bullet");
    RegisterBulletClass<PlayerHowitzerBullet>("enhanced_howitzer_bullet");

    RegisterBulletClass<PlayerRotatingWaterBullet>("obj_rotating_water_gun_bullet");
    RegisterBulletClass<PlayerRotatingWaterBullet>("rotating_water_gun_bullet");
}

void EnsurePlayerCardDef(BattleWorld& world) {
    if (world.FindCardDef("player") != nullptr) return;
    CardDef def{};
    def.id = "player";
    def.featureType = "normal";
    def.attackType = AttackType::Shooter;
    def.layer = CardLayer::Main;
    def.cardSlotSprite = "spr_player_character";
    def.plusShapeThreshold = 0;
    def.nocturnalWakeShape = 0;

    CardShapeStats st{};
    st.name = "主角";
    st.shape = 0;
    st.description = "战场主角（两栖）";
    st.plantType = "normal";
    st.featureType = "amphi";
    st.targetCard = "none";
    st.hp.fill(kPlayerBaseHp);
    st.cost.fill(0);
    st.atk.fill(0.0f);
    st.range.fill(0.0f);
    st.cooldown.fill(0);
    st.cycle.fill(78);
    def.shapes.push_back(st);
    world.RegisterCardDef(def);
}

} // namespace

// ==================== BattlePlayerSystem ====================

std::vector<BattlePlayerSystem::GemRuntime>* BattlePlayerSystem::SlotGems(const std::string& slot) {
    if (slot == "main_weapon") return &mainGems_;
    if (slot == "secondary_weapon") return &secondaryGems_;
    if (slot == "super_weapon") return &superGems_;
    return nullptr;
}

const std::vector<BattlePlayerSystem::GemRuntime>* BattlePlayerSystem::SlotGems(const std::string& slot) const {
    if (slot == "main_weapon") return &mainGems_;
    if (slot == "secondary_weapon") return &secondaryGems_;
    if (slot == "super_weapon") return &superGems_;
    return nullptr;
}

const BattlePlayerSystem::GemRuntime* BattlePlayerSystem::FindGemIn(
    const std::vector<GemRuntime>& list,
    const std::string& id
) const {
    for (const auto& rt : list) {
        if (rt.def.id == id) return &rt;
    }
    return nullptr;
}

BattlePlayerSystem::GemRuntime* BattlePlayerSystem::FindGemMutable(
    std::vector<GemRuntime>& list,
    const std::string& id
) {
    for (auto& rt : list) {
        if (rt.def.id == id) return &rt;
    }
    return nullptr;
}

void BattlePlayerSystem::InitGemCooldowns() {
    activeGemIndices_.clear();
    for (size_t i = 0; i < mainGems_.size(); ++i) {
        GemRuntime& rt = mainGems_[i];
        if (IsActiveGemId(rt.def.id)) {
            rt.cooldownTimer = std::max(0, rt.def.firstCooldown) * 60;
            activeGemIndices_.push_back(i);
        } else if (rt.def.id == "flame_recover_gem") {
            rt.cooldownTimer = std::max(0, rt.def.firstCooldown) * 60;
        }
    }
}

void BattlePlayerSystem::ResetForBattle(
    BattleWorld& world,
    const SaveData& save,
    const ProgressionSystem& prog
) {
    *this = BattlePlayerSystem{};
    RegisterPlayerBehaviors();
    EnsurePlayerCardDef(world);

    const auto loadWeapon = [&](const std::string& slot, WeaponDef& outDef) -> bool {
        const std::string id = prog.GetEquippedWeaponInSlot(save, slot);
        if (id.empty()) return false;
        const WeaponDef* found = prog.FindWeapon(id);
        if (!found) return false;
        outDef = *found;
        return true;
    };
    hasMainWeapon_ = loadWeapon("main_weapon", mainWeapon_);
    hasSecondaryWeapon_ = loadWeapon("secondary_weapon", secondaryWeapon_);
    hasSuperWeapon_ = loadWeapon("super_weapon", superWeapon_);

    const auto loadGems = [&](const std::string& slot, std::vector<GemRuntime>& out) {
        out.clear();
        for (int i = 0; i < 3; ++i) {
            const std::string key = "equip_gem_n:" + slot + ":" + std::to_string(i);
            const auto it = save.materials.find(key);
            if (it == save.materials.end() || it->second <= 0) continue;
            const GemDef* gd = prog.FindGemByNumericId(it->second);
            if (!gd) continue;
            GemRuntime rt{};
            rt.def = *gd;
            rt.level = std::clamp(prog.GetGemLevel(save, gd->id), 0, gd->maxLevel);
            rt.cooldownTimer = 0;
            rt.triggered = false;
            out.push_back(std::move(rt));
        }
        if (out.empty()) {
            const auto it = save.materials.find("equip_gem:" + slot);
            if (it != save.materials.end() && it->second > 0) {
                if (const GemDef* gd = prog.FindGemByNumericId(it->second)) {
                    GemRuntime rt{};
                    rt.def = *gd;
                    rt.level = std::clamp(prog.GetGemLevel(save, gd->id), 0, gd->maxLevel);
                    rt.cooldownTimer = 0;
                    rt.triggered = false;
                    out.push_back(std::move(rt));
                }
            }
        }
    };
    loadGems("main_weapon", mainGems_);
    loadGems("secondary_weapon", secondaryGems_);
    loadGems("super_weapon", superGems_);

    // Player attire (default spr_player_character, supports spr_player_attire_1..14).
    attireId_ = prog.GetEquippedPlayerAttire(save);
    attireSprite_ = "spr_player_character";
    if (!attireId_.empty()) {
        const AttireDef* ad = prog.FindAttire(attireId_);
        if (ad && !ad->sprites.empty() && !ad->sprites[0].empty()) {
            attireSprite_ = ad->sprites[0];
        } else if (attireId_.rfind("player_attire_", 0) == 0) {
            attireSprite_ = "spr_" + attireId_;
        } else if (attireId_.rfind("spr_player_attire_", 0) == 0) {
            attireSprite_ = attireId_;
        }
    }

    // Secondary weapon shield & health gem HP bonuses.
    maxHpBonusShield_ = hasSecondaryWeapon_
        ? std::max(0, static_cast<int>(std::lround(secondaryWeapon_.hpIncrease)))
        : 0;
    if (const GemRuntime* hg = FindGemIn(secondaryGems_, "health_gem")) {
        const float base = hg->def.hpIncrease > 0.0f ? hg->def.hpIncrease : 20.0f;
        maxHpBonusHealthGem_ = static_cast<int>(std::lround(base)) * (hg->level + 1);
    }

    // Main slot gems.
    for (const auto& rt : mainGems_) {
        if (rt.def.id == "attack_gem") {
            hasAttackGem_ = true;
            attackGemLevel_ = rt.level;
        } else if (rt.def.id == "flame_recover_gem") {
            hasFlameRecoverGem_ = true;
            flameRecoverLevel_ = rt.level;
        }
    }
    InitGemCooldowns();

    // Secondary slot passives.
    for (const auto& rt : secondaryGems_) {
        const std::string& id = rt.def.id;
        const int lv = rt.level;
        if (id == "produce_gem") {
            hasProduceGem_ = true;
            produceCycleFrames_ = std::max(1, PickInt(rt.def.cycle, lv, 25)) * 60;
            produceFlameValue_ = PickInt(rt.def.flameValue, lv, 5);
            produceFirstDelayFrames_ = std::max(1, rt.def.firstProduceDelay) * 60;
            produceFirstDone_ = false;
        } else if (id == "slow_down_gem") {
            hasSlowDownGem_ = true;
            const float sec = PickFloat(rt.def.cooldown, lv, 20.0f);
            slowDownCycleFrames_ = std::max(1, static_cast<int>(std::lround(sec * 60.0f)));
        } else if (id == "bleed_gem") {
            hasBleedGem_ = true;
            bleedDamage_ = PickFloat(rt.def.atk, lv, 0.0f);
        } else if (id == "guard_gem") {
            hasGuardGem_ = true;
            guardMaxHpIncrease_ = PickFloat(rt.def.maxHpIncrease, lv, 0.0f);
        } else if (id == "strength_gem") {
            hasStrengthGem_ = true;
            strengthAtkRatio_ = PickFloat(rt.def.atkRatio, lv, 0.0f);
        }
    }

    // Super slot passives.
    for (const auto& rt : superGems_) {
        const std::string& id = rt.def.id;
        const int lv = rt.level;
        if (id == "gale_gem") {
            hasGaleGem_ = true;
            galeLevel_ = lv;
        } else if (id == "power_gem") {
            hasPowerGem_ = true;
            powerLevel_ = lv;
        } else if (id == "transform_gem") {
            hasTransformGem_ = true;
            transformFlameValue_ = PickInt(rt.def.value, lv, 0);
        } else if (id == "ice_gem") {
            hasIceGem_ = true;
            const float sec = PickFloat(rt.def.iceTime, lv, 0.5f);
            iceSlowFrames_ = std::max(0, static_cast<int>(std::lround(sec * 60.0f)));
        }
    }
}

void BattlePlayerSystem::SetDeployArmed(bool armed) {
    deployArmed_ = armed && !deployed_;
}

bool BattlePlayerSystem::CanDeployAt(const BattleWorld& world, int col, int row) const {
    if (deployed_) return false;
    const GridCell* cell = world.GetCell(col, row);
    if (!cell) return false;
    if (cell->terrain == TerrainType::Void || cell->terrain == TerrainType::Blocked) {
        return false;
    }
    return cell->cardLayers[static_cast<int>(CardLayer::Main)] == kInvalidEntityId;
}

bool BattlePlayerSystem::DeployAt(BattleWorld& world, int col, int row) {
    if (!CanDeployAt(world, col, row)) return false;
    const GridCell* cell = world.GetCell(col, row);
    if (!cell) return false;
    if (cell->terrain == TerrainType::Water &&
        cell->cardLayers[static_cast<int>(CardLayer::Base)] == kInvalidEntityId) {
        world.SpawnCardDirect("wooden_plate", col, row, 0, 0);
    }

    const EntityId pid = world.SpawnCardDirect("player", col, row, 0, 0);
    if (pid == kInvalidEntityId) return false;
    CardBase* pc = world.FindCard(pid);
    if (!pc) return false;

    const float totalHp = kPlayerBaseHp +
        static_cast<float>(maxHpBonusShield_ + maxHpBonusHealthGem_);
    pc->hp = totalHp;
    pc->maxHp = totalHp;
    pc->canShovelRemove = false;
    pc->shapeFeature = "amphi";
    pc->spriteName = attireSprite_;
    pc->layer = CardLayer::Main;
    pc->invincible = false;
    pc->cycle = 78;
    pc->originCycle = 78;

    deployed_ = true;
    deployArmed_ = false;
    playerCardId_ = pid;
    playerCol_ = col;
    playerRow_ = row;
    playerX_ = pc->x;
    playerY_ = pc->y;
    playerTick_ = 0;
    mainAttackTimer_ = 0;
    superAttackTimer_ = 0;
    produceFirstDone_ = false;
    holyTimer_ = 0;
    guardBuffedCards_.clear();
    strengthBuffedCards_.clear();
    lastHotkeyCode_ = 0;

    ApplyFieldBuffs(world, *pc);
    BattleEventBus::Instance().EmitSfx("snd_place1", 0.8f);
    return true;
}

void BattlePlayerSystem::Step(BattleWorld& world, const InputState& input) {
    if (!deployed_) {
        lastHotkeyCode_ = input.lastKeyCode;
        if (deployArmed_ && input.leftPressed) {
            const GridCoord gc = world.WorldToGrid(input.mouseX, input.mouseY);
            if (gc.valid) {
                DeployAt(world, gc.col, gc.row);
            }
        }
        return;
    }

    if (!world.IsPaused() && world.GetOutcome() == BattleOutcome::InProgress) {
        TickGameplay(world);
    }

    if (world.GetOutcome() == BattleOutcome::InProgress) {
        if (input.leftPressed) {
            for (size_t i = 0; i < activeGemIndices_.size(); ++i) {
                const float cx = static_cast<float>(kActiveGemAnchorX);
                const float cy = static_cast<float>(kActiveGemAnchorY) +
                                 static_cast<float>(i) * static_cast<float>(kActiveGemStepY);
                if (input.mouseX >= cx - 40.0f && input.mouseX <= cx + 40.0f &&
                    input.mouseY >= cy - 40.0f && input.mouseY <= cy + 40.0f) {
                    AttemptTriggerActiveGem(world, i);
                    break;
                }
            }
        }
        const int32_t key = input.lastKeyCode;
        if (key != 0 && key != lastHotkeyCode_) {
            const int idx = HotkeyToGemIndex(key);
            if (idx >= 0) {
                AttemptTriggerActiveGem(world, static_cast<size_t>(idx));
            }
        }
        lastHotkeyCode_ = key;
    } else {
        lastHotkeyCode_ = input.lastKeyCode;
    }
    PruneVisuals(world);
}

bool BattlePlayerSystem::IsActiveGemTriggered(size_t idx) const {
    if (idx >= activeGemIndices_.size()) return false;
    return mainGems_[activeGemIndices_[idx]].triggered;
}

bool BattlePlayerSystem::AttemptTriggerActiveGem(BattleWorld& world, size_t idx) {
    if (!deployed_ || idx >= activeGemIndices_.size()) return false;
    if (world.GetOutcome() != BattleOutcome::InProgress) return false;
    GemRuntime& rt = mainGems_[activeGemIndices_[idx]];
    if (rt.cooldownTimer > 0) return false;
    return ExecuteActiveGem(world, idx);
}

bool BattlePlayerSystem::TriggerActiveGem(BattleWorld& world, size_t idx) {
    if (!deployed_ || idx >= activeGemIndices_.size()) return false;
    if (world.GetOutcome() != BattleOutcome::InProgress) return false;
    return ExecuteActiveGem(world, idx);
}

void BattlePlayerSystem::AddSpriteFx(SpriteFx fx) {
    spriteFx_.push_back(std::move(fx));
}

void BattlePlayerSystem::AddBanner(const std::string& gemId, uint64_t now) {
    std::string sprite = "spr_";
    const std::string suffix = "_gem";
    if (gemId.size() > suffix.size() &&
        gemId.compare(gemId.size() - suffix.size(), suffix.size(), suffix) == 0) {
        sprite += gemId.substr(0, gemId.size() - suffix.size());
    } else {
        sprite += gemId;
    }
    sprite += "_gem_text";
    BannerFx b{};
    b.sprite = sprite;
    b.startTick = now;
    banners_.push_back(std::move(b));
}

void BattlePlayerSystem::AddSlowdownVisuals(
    const BattleWorld& world,
    int centerCol,
    int centerRow,
    uint64_t now
) {
    for (int dr = -1; dr <= 1; ++dr) {
        for (int dc = -1; dc <= 1; ++dc) {
            const int c = centerCol + dc;
            const int r = centerRow + dr;
            if (!world.IsInsideGrid(c, r)) continue;
            const WorldPos pos = world.GridToWorld(c, r);
            SpriteFx fx{};
            fx.sprite = "spr_slowdown_gem_effect";
            fx.x = pos.x;
            fx.y = pos.y;
            fx.startTick = now;
            fx.duration = 35;
            fx.scale = 1.8f;
            fx.depth = -497.0f;
            AddSpriteFx(std::move(fx));
        }
    }
}

bool BattlePlayerSystem::ExecuteActiveGem(BattleWorld& world, size_t idx) {
    if (idx >= activeGemIndices_.size()) return false;
    GemRuntime& rt = mainGems_[activeGemIndices_[idx]];
    CardBase* player = world.FindCard(playerCardId_);
    if (!player || !player->alive || player->hp <= 0.0f) return false;

    const std::string& id = rt.def.id;
    const int lv = rt.level;
    const int rows = world.GetRows();
    const int cols = world.GetCols();
    const int pr = player->gridRow;
    const uint64_t now = world.GetBattleTick();

    if (id == "laser_gem") {
        const int range = std::max(1, PickInt(rt.def.range, lv, 1));
        int startRow = 0;
        int count = 0;
        ComputeGemRowSpan(pr, rows, range, startRow, count);
        for (int r = startRow; r < startRow + count; ++r) {
            for (const auto& up : world.GetEnemies()) {
                EnemyBase* e = up.get();
                if (!e || !e->alive || e->hp <= 0.0f) continue;
                if (e->gridRow == r) {
                    BombHitEnemy(world, *e, 900.0f);
                }
            }
            SpriteFx fx{};
            fx.sprite = "spr_laser_gem_effect";
            fx.x = kGridOffsetX - 150.0f;
            fx.y = world.GridToWorld(0, r).y + 35.0f;
            fx.startTick = now;
            fx.duration = 90;
            fx.scale = 1.8f;
            fx.moveVX = 15.0f;
            fx.depth = -500.0f;
            AddSpriteFx(std::move(fx));
        }
        BattleEventBus::Instance().EmitSfx("snd_button", 0.7f);
    } else if (id == "bomb_gem") {
        static const int kBombCols[5] = {7, 5, 7, 5, 7};
        static const int kBombRows[5] = {1, 2, 3, 4, 5};
        for (int i = 0; i < 5; ++i) {
            if (cols <= 0 || rows <= 0) break;
            int bc = kBombCols[i];
            int br = kBombRows[i];
            if (bc >= cols) bc = cols - 1;
            if (br >= rows) br = rows - 1;
            const WorldPos pos = world.GridToWorld(bc, br);
            for (const auto& up : world.GetEnemies()) {
                EnemyBase* e = up.get();
                if (!e || !e->alive || e->hp <= 0.0f) continue;
                if (!BombInBlast(*e, pos.x, br, 200.0f, 1)) continue;
                BombHitEnemy(world, *e, 900.0f);
            }
            for (int rr = br - 1; rr <= br + 1; ++rr) {
                for (int cc = 0; cc < cols; ++cc) {
                    GridCell* cell = world.GetCellMutable(cc, rr);
                    if (!cell || !cell->hasLadder) continue;
                    const WorldPos cp = world.GridToWorld(cc, rr);
                    if (std::fabs(cp.x - pos.x) < 200.0f) {
                        cell->hasLadder = false;
                    }
                }
            }
            SpriteFx fx{};
            fx.sprite = "spr_bomb_gem_explode";
            fx.x = pos.x;
            fx.y = pos.y + 30.0f;
            fx.startTick = now;
            fx.duration = 40;
            fx.scale = 1.8f;
            fx.depth = -500.0f;
            AddSpriteFx(std::move(fx));
        }
        BattleEventBus::Instance().EmitSfx("snd_coke_bomb_explode", 0.8f);
    } else if (id == "cateye_gem") {
        const int range = std::max(1, PickInt(rt.def.range, lv, 1));
        int startRow = 0;
        int count = 0;
        ComputeGemRowSpan(pr, rows, range, startRow, count);
        for (int r = startRow; r < startRow + count; ++r) {
            world.SpawnExtraRowGuard(r, 631.5f, 4.0f, "spr_cat");
        }
        BattleEventBus::Instance().EmitSfx("snd_button", 0.7f);
    } else if (id == "freeze_gem") {
        for (const auto& up : world.GetEnemies()) {
            EnemyBase* e = up.get();
            if (!e || !e->alive || e->hp <= 0.0f) continue;
            if (e->frozenTimer < kFreezeDurationFrames) {
                e->frozenTimer = kFreezeDurationFrames;
            }
            e->isFrozen = true;
            if (e->iceTimer < kFreezeSlowDurationFrames) {
                e->iceTimer = kFreezeSlowDurationFrames;
            }
            e->isSlowdown = true;
        }
        for (int r = 0; r < rows; ++r) {
            SpriteFx fx{};
            fx.sprite = "spr_freeze_gem_spawn";
            fx.x = kGridOffsetX - 40.0f;
            fx.y = world.GridToWorld(0, r).y + 35.0f;
            fx.startTick = now;
            fx.duration = 120;
            fx.scale = 1.8f;
            fx.depth = -500.0f;
            AddSpriteFx(std::move(fx));
        }
        BattleEventBus::Instance().EmitSfx("snd_button", 0.7f);
    } else if (id == "starlight_gem") {
        int amount = PickInt(rt.def.starAmount, lv, 2);
        if (amount < 1) amount = 1;
        std::vector<std::pair<int, int>> chosen;
        const int minCol = (cols == 9) ? 6 : std::max(0, cols - 3);
        int attempts = 0;
        while (static_cast<int>(chosen.size()) < amount && attempts < 500) {
            if (cols <= 0 || rows <= 0) break;
            ++attempts;
            const int rx = world.NextRandomInt(minCol, cols - 1);
            const int ry = world.NextRandomInt(0, rows - 1);
            bool dup = false;
            for (const auto& p : chosen) {
                if (p.first == rx && p.second == ry) {
                    dup = true;
                    break;
                }
            }
            if (!dup) {
                chosen.push_back({rx, ry});
            } else if (static_cast<int>(chosen.size()) >= (cols - minCol) * rows) {
                break;
            }
        }
        for (const auto& p : chosen) {
            const WorldPos pos = world.GridToWorld(p.first, p.second);
            const float hx = pos.x + 8.0f;
            const float hy = pos.y + 10.0f;
            for (const auto& up : world.GetEnemies()) {
                EnemyBase* e = up.get();
                if (!e || !e->alive || e->hp <= 0.0f) continue;
                if (e->gridRow != p.second) continue;
                const float dx = e->x - hx;
                const float dy = e->y - hy;
                if (std::hypot(dx, dy) < 80.0f) {
                    e->OnTakeDamage(world, 900.0f, DamageType::TrueDamage);
                }
            }
            world.SpawnFlame(hx, hy - 50.0f, hy, 25);
            SpriteFx fx{};
            fx.sprite = "spr_starlight_gem_effect";
            fx.x = hx;
            fx.y = hy;
            fx.startTick = now;
            fx.duration = 75;
            fx.scale = 1.8f;
            fx.depth = -500.0f;
            AddSpriteFx(std::move(fx));
        }
        BattleEventBus::Instance().EmitSfx("snd_button", 0.7f);
    } else if (id == "holy_gem") {
        const float sec = PickFloat(rt.def.maxTime, lv, 2.0f);
        const int frames = std::max(1, static_cast<int>(std::lround(sec * 60.0f)));
        holyTimer_ = std::max(holyTimer_, frames);
        holyStartTick_ = now;
        for (const auto& up : world.GetCards()) {
            CardBase* c = up.get();
            if (!c || !c->alive) continue;
            if (c->hp < c->maxHp) {
                c->hp = c->maxHp;
                BattleEventBus::Instance().EmitVfx(
                    "spr_card_heal_effect", c->x, c->y + 30.0f, 1.6f, 18);
            }
        }
        BattleEventBus::Instance().EmitSfx("snd_button", 0.7f);
    }

    AddBanner(id, now);
    rt.triggered = true;
    rt.cooldownTimer = GemCooldownFrames(rt.def, lv);
    usedWeaponsOrGems_ = true;
    return true;
}

void BattlePlayerSystem::TickGameplay(BattleWorld& world) {
    CardBase* player = world.FindCard(playerCardId_);
    if (!player || !player->alive || player->hp <= 0.0f) return;

    playerCol_ = player->gridCol;
    playerRow_ = player->gridRow;
    playerX_ = player->x;
    playerY_ = player->y;
    ++playerTick_;

    TickActiveGemTimers();
    TickFlameRecoverGem(world);
    ApplyFieldBuffs(world, *player);
    TickSecondaryGems(world, *player);
    TickGuardHeal(world, *player);
    TickMainWeapon(world, *player);
    TickSuperWeapon(world, *player);
    TickHolyGem(world);
}

void BattlePlayerSystem::TickActiveGemTimers() {
    for (size_t idx : activeGemIndices_) {
        if (idx >= mainGems_.size()) continue;
        GemRuntime& rt = mainGems_[idx];
        if (rt.cooldownTimer > 0) {
            --rt.cooldownTimer;
        }
    }
}

void BattlePlayerSystem::TickFlameRecoverGem(BattleWorld& world) {
    if (!hasFlameRecoverGem_) return;
    GemRuntime* rt = FindGemMutable(mainGems_, "flame_recover_gem");
    if (!rt) return;
    if (rt->cooldownTimer > 0) {
        --rt->cooldownTimer;
        return;
    }
    const int amount = std::max(1, PickInt(rt->def.flameAmount, rt->level, 1));
    const int value = PickInt(rt->def.flameValue, rt->level, 25);
    for (int i = 0; i < amount; ++i) {
        const int fx = world.NextRandomInt(750, 1600);
        const int fy = world.NextRandomInt(260, 700);
        world.SpawnFlame(static_cast<float>(fx), -40.0f, static_cast<float>(fy), value);
    }
    (void)flameRecoverLevel_;
    const int cd = GemCooldownFrames(rt->def, rt->level);
    rt->cooldownTimer = cd > 0 ? cd : 15 * 60;
}

void BattlePlayerSystem::ApplyFieldBuffs(BattleWorld& world, const CardBase& player) {
    if (!hasGuardGem_ && !hasStrengthGem_) return;
    const int pr = player.gridRow;
    const int pc = player.gridCol;
    for (const auto& up : world.GetCards()) {
        CardBase* c = up.get();
        if (!c || !c->alive || c->id == playerCardId_ || c->cardId == "player") continue;
        if (c->gridRow < pr - 1 || c->gridRow > pr + 1) continue;
        if (c->gridCol < pc - 1 || c->gridCol > pc + 1) continue;
        if (hasGuardGem_) {
            if (guardBuffedCards_.insert(c->id).second) {
                c->maxHp += guardMaxHpIncrease_;
            }
        }
        if (hasStrengthGem_ && c->cardId != "fruit_tart" &&
            c->cardId != "brazier" && c->cardId != "brazier_taurus") {
            if (strengthBuffedCards_.insert(c->id).second) {
                c->atk = c->atk * (strengthAtkRatio_ + 1.0f);
            }
        }
    }
}

void BattlePlayerSystem::TickSecondaryGems(BattleWorld& world, const CardBase& player) {
    const int pr = player.gridRow;
    const int pc = player.gridCol;

    if (hasProduceGem_) {
        bool spawn = false;
        if (!produceFirstDone_) {
            if (playerTick_ >= produceFirstDelayFrames_) {
                spawn = true;
                produceFirstDone_ = true;
            }
        } else if (produceCycleFrames_ > 0 && playerTick_ > 0 &&
                   playerTick_ % produceCycleFrames_ == 0) {
            spawn = true;
        }
        if (spawn) {
            world.SpawnFlame(player.x, player.y - 50.0f, player.y + 10.0f, produceFlameValue_);
        }
    }

    if (hasSlowDownGem_ && slowDownCycleFrames_ > 0 && playerTick_ > 0 &&
        playerTick_ % slowDownCycleFrames_ == 0) {
        for (const auto& up : world.GetEnemies()) {
            EnemyBase* e = up.get();
            if (!e || !e->alive || e->hp <= 0.0f) continue;
            if (std::abs(e->gridRow - pr) <= 1 && std::abs(e->gridCol - pc) <= 1) {
                if (e->iceTimer < kSlowdownAuraFrames) {
                    e->iceTimer = kSlowdownAuraFrames;
                }
                e->isSlowdown = true;
            }
        }
        AddSlowdownVisuals(world, pc, pr, world.GetBattleTick());
    }

    if (hasBleedGem_ && bleedDamage_ > 0.0f && playerTick_ > 0 && playerTick_ % 60 == 0) {
        for (const auto& up : world.GetEnemies()) {
            EnemyBase* e = up.get();
            if (!e || !e->alive || e->hp <= 0.0f) continue;
            if (std::abs(e->gridRow - pr) > 1) continue;
            const float dx = e->x - player.x;
            const float dy = e->y - player.y;
            if (std::sqrt(dx * dx + dy * dy) < 250.0f) {
                e->OnTakeDamage(world, bleedDamage_, DamageType::TrueDamage);
            }
        }
    }
}

void BattlePlayerSystem::TickGuardHeal(BattleWorld& world, const CardBase& player) {
    if (!hasGuardGem_) return;
    if (playerTick_ <= 0 || playerTick_ % 60 != 0) return;
    const int pr = player.gridRow;
    const int pc = player.gridCol;
    for (const auto& up : world.GetCards()) {
        CardBase* c = up.get();
        if (!c || !c->alive || c->id == playerCardId_ || c->cardId == "player") continue;
        if (c->gridRow < pr - 1 || c->gridRow > pr + 1) continue;
        if (c->gridCol < pc - 1 || c->gridCol > pc + 1) continue;
        if (c->hp < c->maxHp) {
            c->hp = std::min(c->maxHp, c->hp + kGuardHealPerSecond);
            BattleEventBus::Instance().EmitVfx(
                "spr_card_heal_effect", c->x, c->y + 30.0f, 1.6f, 18);
        }
    }
}

void BattlePlayerSystem::TickHolyGem(BattleWorld& world) {
    if (holyTimer_ <= 0) return;
    for (const auto& up : world.GetCards()) {
        CardBase* c = up.get();
        if (!c || !c->alive) continue;
        if (c->hp < c->maxHp) {
            c->hp = c->maxHp;
            BattleEventBus::Instance().EmitVfx(
                "spr_card_heal_effect", c->x, c->y + 30.0f, 1.6f, 18);
        }
    }
    --holyTimer_;
    if (holyTimer_ < 0) holyTimer_ = 0;
}

float BattlePlayerSystem::MainWeaponDamage() const {
    if (!hasMainWeapon_) return 0.0f;
    if (hasAttackGem_) {
        return PickFloat(mainWeapon_.atkImpact, attackGemLevel_, mainWeapon_.atk);
    }
    return mainWeapon_.atk;
}

bool BattlePlayerSystem::MainWeaponHasTarget(const BattleWorld& world, const CardBase& player) const {
    if (!hasMainWeapon_) return false;
    const int cols = world.GetCols();
    const int row = player.gridRow;
    const int col = player.gridCol;
    if (mainWeapon_.id == "poseidon_dart_gun") {
        for (const auto& up : world.GetEnemies()) {
            const EnemyBase* e = up.get();
            if (e && e->alive && e->hp > 0.0f && e->y > 0.0f) return true;
        }
        return false;
    }
    const int rowReach = (mainWeapon_.id == "steel_claw_gun") ? 1 : 0;
    for (const auto& up : world.GetEnemies()) {
        const EnemyBase* e = up.get();
        if (!e || !e->alive || e->hp <= 0.0f) continue;
        if (e->gridCol < col || e->gridCol > cols + 1) continue;
        if (std::abs(e->gridRow - row) <= rowReach) return true;
    }
    return false;
}

void BattlePlayerSystem::FireMainWeapon(BattleWorld& world, const CardBase& player) {
    if (!hasMainWeapon_) return;
    const std::string& id = mainWeapon_.id;
    const float dmg = MainWeaponDamage();
    const int row = player.gridRow;
    const float px = player.x;
    const float rowY = player.y;
    const int rows = world.GetRows();
    const int cols = world.GetCols();

    auto spawnStraight = [&](const char* bulletId, float sx, float damage,
                             DamageType type, const char* sprite) {
        PlayerStraightBullet* b = SpawnTypedBullet<PlayerStraightBullet>(
            world, bulletId, sx, rowY, row, damage, type);
        if (b) {
            b->spriteName = sprite;
            b->moveSpeed = 8.0f;
            b->vx = 8.0f;
            b->vy = 0.0f;
            b->damageType = type;
        }
    };
    auto spawnIce = [&](float sx, float damage) {
        PlayerIceBullet* b = SpawnTypedBullet<PlayerIceBullet>(
            world, "obj_icegun_bullet", sx, rowY, row, damage, DamageType::Ice);
        if (b) {
            b->spriteName = "spr_icegun_bullet";
            b->moveSpeed = 8.0f;
            b->vx = 8.0f;
            b->vy = 0.0f;
        }
    };
    auto spawnPipe = [&](float sx, float speed, int targetRow) {
        PlayerWaterPipeBullet* b = SpawnTypedBullet<PlayerWaterPipeBullet>(
            world, "obj_waterpipe_bullet", sx, rowY, row, dmg, DamageType::Normal);
        if (b) {
            b->spriteName = "spr_waterpipe_bullet";
            b->moveSpeed = speed;
            b->vx = speed;
            b->vy = 0.0f;
            if (targetRow >= 0 && targetRow != row) {
                b->targetRow = targetRow;
                b->targetY = world.GridToWorld(0, targetRow).y;
            } else {
                b->targetRow = -1;
            }
        }
    };
    auto findNearestAhead = [&]() -> EnemyBase* {
        EnemyBase* best = nullptr;
        for (const auto& up : world.GetEnemies()) {
            EnemyBase* e = up.get();
            if (!e || !e->alive || e->hp <= 0.0f) continue;
            if (e->gridRow != row) continue;
            if (e->gridCol < player.gridCol || e->gridCol > cols + 1) continue;
            if (!best || e->gridCol < best->gridCol) best = e;
        }
        return best;
    };
    auto spawnIceEgg = [&](float sx) {
        EnemyBase* target = findNearestAhead();
        float tx = sx + 4.5f * kGridCellSizeX;
        float flight = 45.0f;
        if (target) {
            const float dx = target->x - sx;
            flight = std::clamp(30.0f + (dx / 1000.0f) * 45.0f, 30.0f, 75.0f);
            float pred = target->x - target->moveSpeed * flight - 50.0f;
            if (pred < sx) pred = sx;
            tx = pred;
        }
        PlayerIceEggBullet* b = SpawnTypedBullet<PlayerIceEggBullet>(
            world, "obj_iceeggboilerpult_bullet", sx, rowY, row, dmg, DamageType::Ice);
        if (b) {
            b->spriteName = "spr_iceeggboilerpult_bullet";
            b->Init(sx, rowY, tx, rowY, flight);
        }
    };

    if (id == "long_bao_gun") {
        spawnStraight("obj_xiaolongbao_bullet", px + 40.0f, dmg, DamageType::Normal,
                      "spr_xiaolongbao_bullet");
    } else if (id == "star_gun") {
        spawnStraight("obj_xiaolongbao_bullet", px + 40.0f, dmg, DamageType::Normal,
                      "spr_stargun_bullet");
        spawnStraight("obj_xiaolongbao_bullet", px + 80.0f, dmg, DamageType::Normal,
                      "spr_stargun_bullet");
    } else if (id == "ice_gun") {
        spawnIce(px + 40.0f, dmg);
    } else if (id == "cat_gun") {
        PlayerCatBullet* b = SpawnTypedBullet<PlayerCatBullet>(
            world, "obj_catgun_bullet", px + 40.0f, rowY, row, 0.0f, DamageType::Normal);
        if (b) {
            b->spriteName = "spr_catgun_bullet";
            b->moveSpeed = 8.0f;
            b->vx = 8.0f;
            b->vy = 0.0f;
        }
    } else if (id == "mighty_gun") {
        spawnStraight("obj_mightygun_bullet", px, dmg, DamageType::Normal,
                      "spr_mightygun_bullet");
        spawnStraight("obj_mightygun_bullet", px + 40.0f, dmg, DamageType::Normal,
                      "spr_mightygun_bullet");
        spawnStraight("obj_mightygun_bullet", px + 80.0f, dmg, DamageType::Normal,
                      "spr_mightygun_bullet");
        spawnStraight("obj_mightygun_bullet", px + 120.0f, dmg, DamageType::Normal,
                      "spr_mightygun_bullet");
    } else if (id == "steel_claw_gun") {
        spawnPipe(px + 50.0f, 8.0f, -1);
        if (row - 1 >= 0) {
            spawnPipe(px + 50.0f, 8.0f, row - 1);
        } else {
            spawnPipe(px + 30.0f, 8.0f, -1);
        }
        if (row + 1 < rows) {
            spawnPipe(px + 50.0f, 8.0f, row + 1);
        } else {
            spawnPipe(px + 30.0f, 8.0f, -1);
        }
        BattleEventBus::Instance().EmitSfx("snd_shot", 0.6f);
    } else if (id == "bubble_gun") {
        PlayerBubbleBullet* b = SpawnTypedBullet<PlayerBubbleBullet>(
            world, "obj_coffeepot_bullet", px + 50.0f, rowY, row, dmg, DamageType::Pierce);
        if (b) {
            b->spriteName = "spr_coffeepot_bullet";
            b->startX = px + 50.0f;
            b->rangePx = kBubbleRangeCells * kGridCellSizeX;
        }
        BattleEventBus::Instance().EmitSfx("snd_coffee_pot_attack", 0.6f);
    } else if (id == "double_water_gun") {
        spawnPipe(px + 40.0f, 8.0f, -1);
        spawnPipe(px - 40.0f, -8.0f, -1);
        spawnPipe(px - 80.0f, -8.0f, -1);
        BattleEventBus::Instance().EmitSfx("snd_shot", 0.6f);
    } else if (id == "ice_spoon_crossbow") {
        spawnIceEgg(px);
        BattleEventBus::Instance().EmitSfx("snd_throw", 0.6f);
    } else if (id == "poseidon_dart_gun") {
        for (int i = 0; i < 2; ++i) {
            const float sx = px + 40.0f + static_cast<float>(i) * 40.0f;
            PlayerHomingDartBullet* b = SpawnTypedBullet<PlayerHomingDartBullet>(
                world, "obj_takoyaki_bullet", sx, rowY, row, dmg, DamageType::Normal);
            if (b) {
                b->spriteName = "spr_dart_bullet";
                b->moveSpeed = 10.0f;
                b->vx = 10.0f;
                b->vy = 0.0f;
            }
        }
    } else if (id == "ice_mighty_gun") {
        spawnIce(px, dmg);
        spawnIce(px + 40.0f, dmg);
        spawnIce(px + 80.0f, dmg);
        spawnIce(px + 120.0f, dmg);
    } else if (id == "double_ice_crossbow") {
        spawnIceEgg(px);
        spawnIceEgg(px + 40.0f);
        BattleEventBus::Instance().EmitSfx("snd_throw", 0.6f);
    }
}

int BattlePlayerSystem::SuperWeaponCycleFrames() const {
    if (!hasSuperWeapon_) return 0;
    if (hasGaleGem_) {
        const int v = PickInt(superWeapon_.cycleImpact, galeLevel_, superWeapon_.cycle);
        return v > 0 ? v : 1;
    }
    return superWeapon_.cycle > 0 ? superWeapon_.cycle : 1;
}

float BattlePlayerSystem::SuperWeaponDamage() const {
    if (!hasSuperWeapon_) return 0.0f;
    if (hasPowerGem_) {
        return PickFloat(superWeapon_.atkImpact, powerLevel_, superWeapon_.atk);
    }
    return superWeapon_.atk;
}

void BattlePlayerSystem::TickMainWeapon(BattleWorld& world, const CardBase& player) {
    if (!hasMainWeapon_) return;
    if (!MainWeaponHasTarget(world, player)) {
        mainAttackTimer_ = 0;
        return;
    }
    ++mainAttackTimer_;
    const int cyc = std::max(1, mainWeapon_.cycle);
    if (mainAttackTimer_ >= cyc) {
        mainAttackTimer_ = 0;
        FireMainWeapon(world, player);
        usedWeaponsOrGems_ = true;
    }
}

void BattlePlayerSystem::TickSuperWeapon(BattleWorld& world, const CardBase& player) {
    if (!hasSuperWeapon_) return;
    ++superAttackTimer_;
    const int cyc = SuperWeaponCycleFrames();
    if (superAttackTimer_ >= cyc) {
        superAttackTimer_ = 0;
        FireSuperWeapon(world, player);
        usedWeaponsOrGems_ = true;
    }
}

void BattlePlayerSystem::FireSuperWeapon(BattleWorld& world, const CardBase& player) {
    if (!hasSuperWeapon_) return;
    const std::string& id = superWeapon_.id;
    const float dmg = SuperWeaponDamage();
    const int row = player.gridRow;
    const int cols = world.GetCols();

    if (id == "howitzer" || id == "enhanced_howitzer") {
        int targetCol = std::max(0, cols - 1);
        for (const auto& up : world.GetEnemies()) {
            const EnemyBase* e = up.get();
            if (!e || !e->alive || e->hp <= 0.0f) continue;
            if (e->gridRow < row - 1 || e->gridRow > row + 1) continue;
            if (e->gridCol > cols + 1) continue;
            int c = e->gridCol;
            if (c < 0) c = 0;
            if (c >= cols) c = cols - 1;
            targetCol = c;
            break;
        }
        const int count = (id == "enhanced_howitzer") ? 2 : 1;
        for (int i = 0; i < count; ++i) {
            const WorldPos target = world.GridToWorld(targetCol, row);
            const float startY = target.y - kLogicalHeight + (i == 1 ? -120.0f : 0.0f);
            PlayerHowitzerBullet* b = SpawnTypedBullet<PlayerHowitzerBullet>(
                world, "obj_howitzer_bullet", target.x, startY, row, dmg, DamageType::Normal);
            if (b) {
                b->spriteName = "spr_mightygun_bullet";
                b->targetX = target.x;
                b->targetY = target.y;
                b->row = row;
                b->damage = dmg;
                b->moveSpeed = 20.0f;
                b->vx = 0.0f;
                b->vy = 20.0f;
                b->transformFlameValue = hasTransformGem_ ? transformFlameValue_ : 0;
                b->iceFrames = hasIceGem_ ? iceSlowFrames_ : 0;
            }
        }
    } else if (id == "rotating_water_gun") {
        PlayerRotatingWaterBullet* visual = SpawnTypedBullet<PlayerRotatingWaterBullet>(
            world, "obj_rotating_water_gun_bullet", player.x, player.y + 45.0f,
            row, 0.0f, DamageType::Normal);
        (void)visual;
        for (const auto& up : world.GetEnemies()) {
            EnemyBase* e = up.get();
            if (!e || !e->alive || e->hp <= 0.0f) continue;
            if (std::abs(e->gridRow - row) > 2) continue;
            if (std::abs(e->gridCol - player.gridCol) > 2) continue;
            e->OnTakeDamage(world, dmg, DamageType::TrueDamage);
            if (hasIceGem_ && e->alive && e->hp > 0.0f) {
                if (e->iceTimer < iceSlowFrames_) {
                    e->iceTimer = iceSlowFrames_;
                }
                e->isSlowdown = true;
            }
        }
        BattleEventBus::Instance().EmitSfx("snd_coffee_pot_attack", 0.7f);
    }
}

void BattlePlayerSystem::PruneVisuals(const BattleWorld& world) {
    const uint64_t now = world.GetBattleTick();
    spriteFx_.erase(
        std::remove_if(spriteFx_.begin(), spriteFx_.end(),
                       [now](const SpriteFx& fx) {
                           const uint64_t age = now >= fx.startTick ? now - fx.startTick : 0;
                           return age > static_cast<uint64_t>(fx.duration);
                       }),
        spriteFx_.end());
    banners_.erase(
        std::remove_if(banners_.begin(), banners_.end(),
                       [now](const BannerFx& b) {
                           const uint64_t age = now >= b.startTick ? now - b.startTick : 0;
                           return age >= static_cast<uint64_t>(kBannerLifetimeFrames);
                       }),
        banners_.end());
}

void BattlePlayerSystem::Render(
    IRenderBackend* renderer,
    SpriteAtlasManager* sprites,
    TextAtlasCache* text,
    const BattleWorld& world,
    const InputState& lastInput,
    uint64_t tick
) const {
    (void)tick;
    (void)lastInput;
    const uint64_t now = world.GetBattleTick();

    // Transient gem effects (laser beams, bomb blasts, starlight strikes, freeze/slowdown).
    if (sprites) {
        for (const auto& fx : spriteFx_) {
            const uint64_t age = now >= fx.startTick ? now - fx.startTick : 0;
            if (age > static_cast<uint64_t>(fx.duration)) continue;
            int frame = 0;
            if (const SpriteMeta* meta = sprites->FindSprite(fx.sprite)) {
                if (!meta->frames.empty()) {
                    const int n = static_cast<int>(meta->frames.size());
                    const int rawFrame = static_cast<int>(
                        age * static_cast<uint64_t>(n) /
                        static_cast<uint64_t>(std::max(1, fx.duration)));
                    frame = std::min(n - 1, rawFrame);
                }
            }
            const float fxp = fx.x + fx.moveVX * static_cast<float>(age);
            const float fyp = fx.y + fx.moveVY * static_cast<float>(age);
            sprites->DrawSprite(fx.sprite, frame, fxp, fyp, fx.scale, fx.scale,
                                0.0f, ColorRGBA::White(), fx.depth);
        }
    }

    // Holy gem field effect while its duration is active.
    if (sprites && holyTimer_ > 0) {
        const int cols = std::max(1, world.GetCols());
        const int rows = std::max(1, world.GetRows());
        const int fc = std::min(4, cols - 1);
        const int fr = std::min(3, rows - 1);
        const WorldPos center = world.GridToWorld(fc, fr);
        const uint64_t age = now >= holyStartTick_ ? now - holyStartTick_ : 0;
        if (age < 175) {
            int frame = 0;
            if (const SpriteMeta* meta = sprites->FindSprite("spr_holy_gem_effect")) {
                if (!meta->frames.empty()) {
                    frame = std::min(static_cast<int>(meta->frames.size()) - 1,
                                     static_cast<int>(age / 5));
                }
            }
            sprites->DrawSprite("spr_holy_gem_effect", frame, center.x, center.y - 200.0f,
                                1.8f, 1.8f, 0.0f, ColorRGBA::White(), -800.0f);
        }
    }

    // Active gem release banners (spr_*_gem_text).
    if (sprites) {
        for (const auto& b : banners_) {
            const uint64_t age = now >= b.startTick ? now - b.startTick : 0;
            if (age >= static_cast<uint64_t>(kBannerLifetimeFrames)) continue;
            int frame = 0;
            if (age < 23) {
                frame = static_cast<int>(age / 3);
            } else if (age < 83) {
                frame = 8;
            } else {
                frame = static_cast<int>((age - 60) / 3);
            }
            if (const SpriteMeta* meta = sprites->FindSprite(b.sprite)) {
                if (!meta->frames.empty()) {
                    frame = std::clamp(frame, 0, static_cast<int>(meta->frames.size()) - 1);
                }
            }
            sprites->DrawSprite(b.sprite, frame, 1040.0f, 260.0f, 1.8f, 1.8f,
                                0.0f, ColorRGBA::White(), -505.0f);
        }
    }

    // Active gem HUD buttons (left side anchors x=390, y=213+idx*80).
    if (deployed_) {
        for (size_t i = 0; i < activeGemIndices_.size(); ++i) {
            const size_t mainIdx = activeGemIndices_[i];
            if (mainIdx >= mainGems_.size()) continue;
            const GemRuntime& rt = mainGems_[mainIdx];
            const float cx = static_cast<float>(kActiveGemAnchorX);
            const float cy = static_cast<float>(kActiveGemAnchorY) +
                             static_cast<float>(i) * static_cast<float>(kActiveGemStepY);
            const std::string& icon = rt.def.icon;

            bool drewIcon = false;
            if (sprites && !icon.empty()) {
                drewIcon = sprites->DrawSprite(icon, 0, cx, cy, 0.9f, 0.9f, 0.0f,
                                               ColorRGBA::White(), -500.0f);
            }
            if (!drewIcon && renderer) {
                SpriteDrawCmd bg{};
                bg.x = cx - 30.0f;
                bg.y = cy - 30.0f;
                bg.w = 60.0f;
                bg.h = 60.0f;
                bg.color = ColorRGBA::FromU32(0x6B5B95FFu);
                bg.depth = -500.0f;
                renderer->Submit(bg);
            }

            if (sprites && rt.level > 0) {
                const int starFrame = std::clamp(rt.level - 1, 0, 15);
                sprites->DrawSprite("spr_star_slot", starFrame, cx - 23.0f, cy - 23.0f,
                                    0.75f, 0.75f, 0.0f, ColorRGBA::White(), -501.0f);
            }

            if (rt.cooldownTimer > 0) {
                if (renderer) {
                    SpriteDrawCmd mask{};
                    mask.x = cx - 32.0f;
                    mask.y = cy - 32.0f;
                    mask.w = 64.0f;
                    mask.h = 64.0f;
                    mask.color = {0.0f, 0.0f, 0.0f, 0.5f};
                    mask.depth = -502.0f;
                    renderer->Submit(mask);
                }
                if (text) {
                    const int sec = rt.cooldownTimer / 60;
                    text->DrawTextStyled(std::to_string(sec), cx, cy, 26.0, 0xFFFFFFFFu,
                                         90.0, TextStyleSpec::HudDigit(true), -503.0f,
                                         true, true);
                }
            }

            if (text && i < 3) {
                static const char* const kHotkeys[3] = {"Z", "X", "C"};
                text->DrawTextStyled(kHotkeys[i], cx - 26.0f, cy + 28.0f, 16.0,
                                     0xFFFFF4C8u, 40.0, TextStyleSpec::Button(true),
                                     -503.0f, true, true);
            }
        }
    }

    // Opening placement ghost/tip/follower is rendered by FvmGameApp's battle scene
    // (Stage 6B uses spr_place_player_tip + 0.5 alpha ground ghost + pointer preview).
}

} // namespace fvm
