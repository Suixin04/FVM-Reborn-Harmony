#include "game/systems/BattlePlayerSystem.h"

#include "game/core/BattleEventBus.h"
#include "game/systems/SpriteAnimSystem.h"
#include "game/core/BehaviorRegistry.h"

#include <algorithm>
#include <cmath>
#include <string>
#include <utility>

namespace fvm {

namespace {

constexpr float kPlayerBaseHp = 600.0f;
constexpr float kPlayerFootOffsetY = 22.0f;
constexpr float kBulletScale16 = 1.6f / 1.8f; // FvmGameApp draws bullets at 1.8f * scale
constexpr float kDegToRad = 3.14159265358979323846f / 180.0f;
constexpr int kWeaponAttackWindupFrames = 6 * 6; // attack_anim(6) * flash_speed(6)
constexpr int kActiveGemAnchorX = 390;
constexpr int kActiveGemAnchorY = 213;
constexpr int kActiveGemStepY = 80;
constexpr int kBannerLifetimeFrames = 102;
constexpr float kBubbleRangePx = 268.0f * 1.8f; // spr_coffeepot_bullet bbox_right(268) * 1.8x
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
        BattleEventBus::Instance().EmitVfx(ashVfx, e.x, e.y + 14.0f, 1.6f, 90);
    }
    SpriteAnimSystem::NotifyEnemyAshKilled(e.id);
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

// ==================== Player Card & Upstream Weapon Targeting ====================

bool IsStationaryObstacleEnemy(const EnemyBase& e) {
    const std::string& id = e.enemyId;
    return id == "obstacle" || id == "barrier" || id == "cactus_mouse_bullet" ||
           id == "angelababy_diamond" || id == "ice_giant_mouse_ice_spike" ||
           id == "ice_giant_mouse_ice_barrier" || id == "snow_giant_mouse_grave" ||
           id == "pharaoh_coffin" || id == "mario_pipeline" ||
           id == "beverage_skill_1_bullet";
}

bool IsBreakdancingEnemy(const EnemyBase& e) {
    return (e.enemyId == "non_mainstream_mouse" || e.enemyId == "little_monster_mouse") &&
           !e.isFrozen && !e.isStun && e.state != EnemyState::Attack &&
           (e.state == EnemyState::Acting || e.spriteName.find("_dance_") != std::string::npos);
}

// Mirrors scripts/can_target_on/can_target_on.gml :: can_target_on("track", enemy_target_type).
bool CanWeaponTargetTrack(const EnemyBase& e) {
    if (!e.alive || e.hp <= 0.0f || e.y <= 0.0f) return false;
    if (e.feature == TargetFeature::Underground || e.state == EnemyState::Dig) return false;
    if (e.enemyId == "ghost_mouse" && e.feature == TargetFeature::Air) return false;
    if (IsStationaryObstacleEnemy(e) || IsBreakdancingEnemy(e)) return false;
    return true;
}

// Mirrors scripts/can_target_on/can_target_on.gml :: can_target_on("throw", enemy_target_type).
bool CanWeaponTargetThrow(const EnemyBase& e) {
    if (!e.alive || e.hp <= 0.0f) return false;
    if (e.feature == TargetFeature::Air ||
        e.feature == TargetFeature::Underground ||
        e.state == EnemyState::Dig) {
        return false;
    }
    if (IsStationaryObstacleEnemy(e) || IsBreakdancingEnemy(e)) return false;
    return true;
}

// Mirrors scripts/can_target_on/can_target_on.gml :: can_hit("pierce", enemy_target_type).
bool CanWeaponHitPierce(const EnemyBase& e) {
    if (!e.alive || e.hp <= 0.0f) return false;
    if (e.feature == TargetFeature::Air ||
        e.feature == TargetFeature::Underground ||
        e.state == EnemyState::Dig) {
        return false;
    }
    const bool submergedDiver =
        (e.feature == TargetFeature::Underwater) ||
        (e.spriteName == "spr_diver_mouse" && e.state != EnemyState::Attack &&
         !e.isFrozen && !e.isStun);
    if (submergedDiver) return false;
    return true;
}

bool WeaponHasTargetOnField(
    const BattleWorld& world,
    const std::string& weaponId,
    int col,
    int row
) {
    const int cols = world.GetCols();
    if (weaponId == "poseidon_dart_gun") {
        // objects/obj_poseidon_dart_gun/Step_0.gml:38: can_target_on("track", target_type) && hp > 0
        for (const auto& up : world.GetEnemies()) {
            const EnemyBase* e = up.get();
            if (e && CanWeaponTargetTrack(*e)) {
                return true;
            }
        }
        return false;
    }
    if (weaponId == "double_water_gun") {
        // objects/obj_double_water_gun/Step_0.gml:38: grid_row == other.grid_row && grid_col <= cols + 1
        for (const auto& up : world.GetEnemies()) {
            const EnemyBase* e = up.get();
            if (e && e->alive && e->hp > 0.0f &&
                e->gridRow == row && e->gridCol <= cols + 1) {
                return true;
            }
        }
        return false;
    }
    if (weaponId == "ice_spoon_crossbow" || weaponId == "double_ice_crossbow") {
        // objects/obj_ice_spoon_crossbow/Step_0.gml:41: same row ahead && can_target_on("throw", target_type)
        for (const auto& up : world.GetEnemies()) {
            const EnemyBase* e = up.get();
            if (e && e->gridRow == row &&
                e->gridCol >= col && e->gridCol <= cols + 1 &&
                CanWeaponTargetThrow(*e)) {
                return true;
            }
        }
        return false;
    }
    // objects/obj_steel_claw_gun/Step_0.gml:38 checks +-1 row ahead;
    // objects/obj_player_character/Step_0.gml:68 & all other main weapons check same row ahead.
    const int rowReach = (weaponId == "steel_claw_gun") ? 1 : 0;
    for (const auto& up : world.GetEnemies()) {
        const EnemyBase* e = up.get();
        if (!e || !e->alive || e->hp <= 0.0f) continue;
        if (std::abs(e->gridRow - row) <= rowReach &&
            e->gridCol >= col && e->gridCol <= cols + 1) {
            return true;
        }
    }
    return false;
}

std::string ResolveMainWeaponBattleSprite(const WeaponDef& w) {
    if (w.id.empty()) return "";
    // Fix upstream weapons_init.gml metadata anomalies where star_gun / bubble_gun
    // stored *_icon in "sprite" even though 14-frame spr_star_gun / spr_bubble_gun exist.
    const std::string canonical = "spr_" + w.id;
    if (w.sprite.empty() ||
        (w.sprite.size() > 5 && w.sprite.compare(w.sprite.size() - 5, 5, "_icon") == 0)) {
        return canonical;
    }
    return w.sprite;
}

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
        attackTimer = 0;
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
        // Ticks sea-salt shield, iceTimer/isSlowdown, frozenTimer/isFrozen,
        // medusaStatueTimer/isMedusaStatue, flashValue decay, and WorldToGrid sync.
        // Returns early at IsNonPeriodicCard("player") so BattlePlayerSystem::TickMainWeapon
        // drives state (Idle 0..7 / Attack 8..13) in 100% lockstep with the main weapon.
        CardBase::OnStep(world);
        if (!alive || hp <= 0.0f) {
            hp = 0.0f;
            alive = false;
            TriggerDefeat(world);
            return;
        }
        // objects/obj_player_character/Step_0.gml:58-63: out-of-combat HP regeneration.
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
        collidesObstacle = true;
        collidesBounce = true;
    }

    void OnStep(BattleWorld& world) override {
        if (world.IsPaused()) return;
        if (collidesBrazier && burnt < maxBurn) {
            const float rowCenterY = (row >= 0 && row < world.GetRows())
                                         ? world.GridToWorld(0, row).y
                                         : y;
            const GridCoord gc = world.WorldToGrid(x, rowCenterY);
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
            const float rowCenterY = (row >= 0 && row < world.GetRows())
                                         ? world.GridToWorld(0, row).y
                                         : y;
            const GridCoord gc = world.WorldToGrid(x, rowCenterY);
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
        collidesObstacle = true;
        SpriteAnimSystem::SetBulletVisualTransform(id, 0.0f, kBulletScale16, kBulletScale16);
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
        collidesBrazier = true;
        collidesObstacle = true;
        collidesBounce = true;
        SpriteAnimSystem::SetBulletVisualTransform(id, 0.0f, kBulletScale16, kBulletScale16);
    }

    void OnUpdateMovement(BattleWorld& /*world*/) override {
        x += vx;
        float dy = 0.0f;
        if (targetRow >= 0) {
            dy = (targetY - y) * 0.15f;
            y += dy;
            if (std::fabs(y - targetY) < 30.0f) {
                row = targetRow;
            }
        }
        float rotRad = (vx < 0.0f) ? 3.14159265f : 0.0f;
        if (std::fabs(dy) > 0.25f) {
            rotRad = std::atan2(dy, vx);
        }
        SpriteAnimSystem::SetBulletVisualTransform(id, rotRad, kBulletScale16, kBulletScale16);
    }
};

class PlayerBubbleBullet final : public BulletBase {
public:
    float startX = 0.0f;
    float rangePx = kBubbleRangePx;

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
                if (!e || e->gridRow != row || !CanWeaponHitPierce(*e)) continue;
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
        damageType = DamageType::Lobbed;
        collidesEnemy = false;
        usesAtkBonus = true;
        targetType = TargetFeature::Land;
        moveSpeed = 0.0f;
        vx = 0.0f;
        vy = 0.0f;
        SpriteAnimSystem::SetBulletVisualTransform(id, 45.0f * kDegToRad, 1.0f, 1.0f);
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
        // Upstream obj_ice_spoon_crossbow/Other_11.gml:30: total_distance_y = 600 -> peak 150px.
        y = startY + (targetY - startY) * u - 4.0f * 150.0f * u * (1.0f - u);
        if (usesAtkBonus && !atkModified) {
            float bestBonus = -1.0f;
            for (const auto& up : world.GetCards()) {
                const CardBase* c = up.get();
                if (!c || !c->alive || c->hp <= 0.0f || c->cardId != "fruit_tart") continue;
                const bool covers =
                    (c->gridRow == row && ((c->shape <= 0 && c->x >= x) || c->shape == 1)) ||
                    (std::abs(c->gridRow - row) <= 1 && c->shape >= 2);
                if (covers && c->atk > bestBonus) bestBonus = c->atk;
            }
            if (bestBonus > 0.0f) {
                damage *= bestBonus;
                atkModified = true;
            }
        }
        // Matches obj_iceeggboilerpult_bullet: image_angle starts at -45 deg and spins -5 deg/frame.
        const float angleDeg = -45.0f - 5.0f * static_cast<float>(timer);
        SpriteAnimSystem::SetBulletVisualTransform(id, -angleDeg * kDegToRad, 1.0f, 1.0f);
        if (u > 0.5f) {
            for (const auto& up : world.GetEnemies()) {
                EnemyBase* e = up.get();
                if (!e || e->gridRow != row || !CanWeaponTargetThrow(*e)) continue;
                if (std::fabs(e->x - x) <= 48.0f) {
                    Explode(world, e->x, e->y + kPlayerFootOffsetY, e->id);
                    return;
                }
            }
        }
        if (elapsed >= flightFrames) {
            Explode(world, targetX, targetY, kInvalidEntityId);
            return;
        }
        if (x > 2200.0f || y > 1200.0f || x < -200.0f || y < -200.0f) alive = false;
    }

private:
    void Explode(BattleWorld& world, float ex, float ey, EntityId hitId) {
        if (!alive) return;
        const float logicalImpactY = ey - kPlayerFootOffsetY;
        EntityId primaryId = hitId;
        if (primaryId == kInvalidEntityId) {
            float best = 90.0f;
            for (const auto& up : world.GetEnemies()) {
                const EnemyBase* e = up.get();
                if (!e || e->gridRow != row || !CanWeaponTargetThrow(*e)) continue;
                const float d = std::hypot(e->x - ex, e->y - logicalImpactY);
                if (d < best) {
                    best = d;
                    primaryId = e->id;
                }
            }
        }
        for (const auto& up : world.GetEnemies()) {
            EnemyBase* e = up.get();
            if (!e || !CanWeaponTargetThrow(*e)) continue;
            if (e->gridRow < row - 1 || e->gridRow > row + 1) continue;
            const float d = std::hypot(e->x - ex, e->y - logicalImpactY);
            const bool isPrimary = (e->id == primaryId);
            if (d >= kIceEggRadius && !isPrimary) continue;
            const float dmg = isPrimary ? damage : damage * kIceEggSplashRatio;
            e->OnTakeDamage(world, dmg, DamageType::Lobbed);
            if (e->alive && e->hp > 0.0f && e->iceTimer < 600) {
                e->iceTimer = 600;
                e->isSlowdown = true;
            }
        }
        BattleEventBus::Instance().EmitVfx("spr_iceeggboilerpult_bullet_effect", ex, ey, 1.8f, 24);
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
        if (target && !CanWeaponTargetTrack(*target)) {
            target = nullptr;
        }

        EnemyBase* bestAir = nullptr;
        EnemyBase* bestAny = nullptr;
        for (const auto& up : world.GetEnemies()) {
            EnemyBase* e = up.get();
            if (!e || !CanWeaponTargetTrack(*e)) continue;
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
            const float ty = (target->y + 34.0f) - 75.0f;
            const float dx = tx - x;
            const float dy = ty - y;
            const float len = std::sqrt(dx * dx + dy * dy);
            if (len <= 36.0f) {
                target->OnTakeDamage(world, damage, DamageType::Normal);
                BattleEventBus::Instance().EmitVfx("spr_takoyaki_bullet_effect", x, y, 1.8f, 6);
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
                std::fabs(((target->y + 34.0f) - 75.0f) - y) <= 50.0f) {
                target->OnTakeDamage(world, damage, DamageType::Normal);
                BattleEventBus::Instance().EmitVfx("spr_takoyaki_bullet_effect", x, y, 1.8f, 6);
                BattleEventBus::Instance().EmitSfx("snd_hit2", 0.5f);
                alive = false;
                return;
            }
        } else {
            targetId = kInvalidEntityId;
            x += moveSpeed;
        }
        // Matches obj_takoyaki_bullet/Step_0.gml:43: image_angle = -timer * 6.
        const float spinRad = 6.0f * static_cast<float>(timer) * kDegToRad;
        SpriteAnimSystem::SetBulletVisualTransform(id, spinRad, 1.0f, 1.0f);
        if (timer > 600 || x > 2200.0f || y > 1200.0f || x < -200.0f || y < -200.0f) {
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
        // Matches obj_howitzer_bullet/Create_0.gml:11: image_angle = 270 (pointing vertically down).
        SpriteAnimSystem::SetBulletVisualTransform(id, 90.0f * kDegToRad, 1.0f, 1.0f);
    }

    void OnStep(BattleWorld& world) override {
        if (world.IsPaused()) return;
        ++timer;
        x = targetX;
        y += 20.0f;
        SpriteAnimSystem::SetBulletVisualTransform(id, 90.0f * kDegToRad, 1.0f, 1.0f);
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
        BattleEventBus::Instance().EmitVfx("spr_coke_bomb_explode", x, y, 1.8f, 35);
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

void EnsureWoodenPlateCardDef(BattleWorld& world) {
    if (world.FindCardDef("wooden_plate") != nullptr) return;
    CardDef def{};
    def.id = "wooden_plate";
    def.featureType = "base";
    def.attackType = AttackType::Support;
    def.layer = CardLayer::Base;
    def.cardSlotSprite = "spr_wooden_plate";

    CardShapeStats st{};
    st.name = "木盘子";
    st.shape = 0;
    st.plantType = "lilypad";
    st.featureType = "water";
    st.targetCard = "none";
    st.hp.fill(300.0f);
    st.cost.fill(25);
    st.atk.fill(0.0f);
    st.range.fill(0.0f);
    st.cooldown.fill(450);
    st.cycle.fill(0);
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
    hudGemIndices_.clear();
    for (size_t i = 0; i < mainGems_.size(); ++i) {
        GemRuntime& rt = mainGems_[i];
        rt.hudSlot = -1;
        rt.activeOrdinal = -1;
        if (IsActiveGemId(rt.def.id)) {
            rt.cooldownTimer = std::max(0, rt.def.firstCooldown) * 60;
            rt.hudSlot = static_cast<int>(hudGemIndices_.size());
            rt.activeOrdinal = static_cast<int>(activeGemIndices_.size());
            activeGemIndices_.push_back(i);
            hudGemIndices_.push_back(i);
        } else if (rt.def.id == "flame_recover_gem") {
            // Upstream Mouse_53.gml:41-45 & obj_flamerecover_gem: flame_recover_gem has
            // obj != noone and spawns in the left HUD bar alongside active gems.
            rt.cooldownTimer = std::max(0, rt.def.firstCooldown) * 60;
            rt.hudSlot = static_cast<int>(hudGemIndices_.size());
            hudGemIndices_.push_back(i);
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
    EnsureWoodenPlateCardDef(world);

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
    if (hasMainWeapon_) loadGems("main_weapon", mainGems_);
    if (hasSecondaryWeapon_) loadGems("secondary_weapon", secondaryGems_);
    if (hasSuperWeapon_) loadGems("super_weapon", superGems_);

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
    // Matches objects/obj_player_character/Mouse_53.gml:13:
    // can_place_at_position(logical_x, logical_y, "normal", "amphi", "none").
    if (world.FindCardDef("player") != nullptr) {
        return world.CanPlaceCard("player", col, row, 0);
    }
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
    // Matches objects/obj_player_character/Mouse_53.gml:27-30:
    // Deploying on water automatically places a free wooden_plate on Base layer.
    if (cell->terrain == TerrainType::Water &&
        cell->cardLayers[static_cast<int>(CardLayer::Base)] == kInvalidEntityId) {
        EnsureWoodenPlateCardDef(world);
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
    const int mainCyc = (hasMainWeapon_ && mainWeapon_.cycle > 0) ? mainWeapon_.cycle : 78;
    pc->invincible = false;
    pc->cycle = mainCyc;
    pc->originCycle = mainCyc;
    pc->attackTimer = 0;
    pc->animIndex = 0.0f;
    pc->state = CardState::Idle;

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
                const size_t mainIdx = activeGemIndices_[i];
                const int slotIdx = (mainIdx < mainGems_.size() && mainGems_[mainIdx].hudSlot >= 0)
                                        ? mainGems_[mainIdx].hudSlot
                                        : static_cast<int>(i);
                const float cx = static_cast<float>(kActiveGemAnchorX);
                const float cy = static_cast<float>(kActiveGemAnchorY) +
                                 static_cast<float>(slotIdx) * static_cast<float>(kActiveGemStepY);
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
            const float spawnX = world.GridToWorld(-1, r).x;
            const float spawnY = world.GridToWorld(0, r).y + 35.0f;
            SpriteFx spawnFx{};
            spawnFx.sprite = "spr_laser_gem_spawn";
            spawnFx.x = spawnX;
            spawnFx.y = spawnY;
            spawnFx.startTick = now;
            spawnFx.delayTicks = 0;
            spawnFx.duration = 100;
            spawnFx.scale = 1.8f;
            spawnFx.depth = -500.0f;
            AddSpriteFx(std::move(spawnFx));

            SpriteFx beamFx{};
            beamFx.sprite = "spr_laser_gem_effect";
            beamFx.x = spawnX - 150.0f;
            beamFx.y = spawnY - 75.0f;
            beamFx.startTick = now;
            beamFx.delayTicks = 70;
            beamFx.duration = 100;
            beamFx.scale = 1.8f;
            beamFx.moveVX = 15.0f;
            beamFx.depth = -500.0f;
            AddSpriteFx(std::move(beamFx));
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
            // Falling bomb shell (11 frames * 5 = 55 ticks; triggers FvmGameApp camera shake)
            // followed by explosion blast (7 frames * 5 = 35 ticks).
            BattleEventBus::Instance().EmitVfx(
                "spr_bomb_gem_effect", pos.x, pos.y + 30.0f, 1.8f, 55);
            SpriteFx fx{};
            fx.sprite = "spr_bomb_gem_explode";
            fx.x = pos.x;
            fx.y = pos.y + 30.0f;
            fx.startTick = now;
            fx.delayTicks = 55;
            fx.duration = 35;
            fx.scale = 1.8f;
            fx.depth = -500.0f;
            AddSpriteFx(std::move(fx));
        }
        BattleEventBus::Instance().EmitSfx("snd_button", 0.7f);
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
        int startRow = 0;
        int count = 0;
        ComputeGemRowSpan(pr, rows, 7, startRow, count);
        for (const auto& up : world.GetEnemies()) {
            EnemyBase* e = up.get();
            if (!e || !e->alive || e->hp <= 0.0f) continue;
            if (e->gridRow < startRow || e->gridRow >= startRow + count) continue;
            if (e->frozenTimer < kFreezeDurationFrames) {
                e->frozenTimer = kFreezeDurationFrames;
            }
            e->isFrozen = true;
            if (e->iceTimer < kFreezeSlowDurationFrames) {
                e->iceTimer = kFreezeSlowDurationFrames;
            }
            e->isSlowdown = true;
        }
        for (int r = startRow; r < startRow + count; ++r) {
            const float spawnX = world.GridToWorld(-1, r).x;
            const float spawnY = world.GridToWorld(0, r).y + 35.0f;
            SpriteFx spawnFx{};
            spawnFx.sprite = "spr_freeze_gem_spawn";
            spawnFx.x = spawnX;
            spawnFx.y = spawnY;
            spawnFx.startTick = now;
            spawnFx.delayTicks = 0;
            spawnFx.duration = 120;
            spawnFx.scale = 1.8f;
            spawnFx.depth = -500.0f;
            AddSpriteFx(std::move(spawnFx));

            SpriteFx waveFx{};
            waveFx.sprite = "spr_freeze_gem_effect";
            waveFx.x = spawnX - 50.0f;
            waveFx.y = spawnY - 75.0f;
            waveFx.startTick = now;
            waveFx.delayTicks = 70;
            waveFx.duration = 100;
            waveFx.scale = 1.8f;
            waveFx.depth = -500.0f;
            AddSpriteFx(std::move(waveFx));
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
                    // Upstream obj_starlight_gem_effect/Step_0.gml:22-31: ash-proof/boss enemies
                    // take 900 damage; non-ash-proof mice are crushed immediately.
                    if (e->isBoss || e->ashProof) {
                        e->OnTakeDamage(world, 900.0f, DamageType::TrueDamage);
                    } else {
                        BattleEventBus::Instance().EmitVfx(
                            "spr_mouse_ash_death", e->x, e->y + 14.0f, 1.6f, 90);
                        SpriteAnimSystem::NotifyEnemyAshKilled(e->id);
                        e->hp = 0.0f;
                    }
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
                    "spr_card_heal_effect", c->x, c->y + 30.0f, 1.6f, 50);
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
                "spr_card_heal_effect", c->x, c->y + 30.0f, 1.6f, 50);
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
                "spr_card_heal_effect", c->x, c->y + 30.0f, 1.6f, 50);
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
    return WeaponHasTargetOnField(world, mainWeapon_.id, player.gridCol, player.gridRow);
}

void BattlePlayerSystem::FireMainWeapon(BattleWorld& world, const CardBase& player) {
    if (!hasMainWeapon_) return;
    const std::string& id = mainWeapon_.id;
    const float dmg = MainWeaponDamage();
    const int row = player.gridRow;
    const float rowY = player.y;
    // Upstream Mouse_53.gml:35 spawns main_weapon_inst at (playerDrawX - 10, playerDrawY - 100);
    // obj_ice_gun/Create_0.gml:18 applies an extra y -= 10.
    // Since playerDrawY = player.y + kPlayerFootOffsetY (22), weaponY = player.y - 78 (-88 for ice_gun),
    // so Other_11.gml's (x + 40, y + 50) resolves to (player.x + 30, player.y - 28), which stays
    // inside row's WorldToGrid band [player.y - 58, player.y + 58) for brazier ignition!
    const float weaponX = player.x - 10.0f;
    const float weaponY = (player.y + kPlayerFootOffsetY) - 100.0f - (id == "ice_gun" ? 10.0f : 0.0f);
    const int rows = world.GetRows();
    const int cols = world.GetCols();

    auto spawnStraight = [&](const char* bulletId, float sx, float sy, float damage,
                             DamageType type, const char* sprite) {
        PlayerStraightBullet* b = SpawnTypedBullet<PlayerStraightBullet>(
            world, bulletId, sx, sy, row, damage, type);
        if (b) {
            b->spriteName = sprite;
            b->moveSpeed = 8.0f;
            b->vx = 8.0f;
            b->vy = 0.0f;
            b->damageType = type;
        }
    };
    auto spawnIce = [&](float sx, float sy, float damage) {
        PlayerIceBullet* b = SpawnTypedBullet<PlayerIceBullet>(
            world, "obj_icegun_bullet", sx, sy, row, damage, DamageType::Ice);
        if (b) {
            b->spriteName = "spr_icegun_bullet";
            b->moveSpeed = 8.0f;
            b->vx = 8.0f;
            b->vy = 0.0f;
        }
    };
    auto spawnPipe = [&](float sx, float sy, float speed, int targetRow) {
        PlayerWaterPipeBullet* b = SpawnTypedBullet<PlayerWaterPipeBullet>(
            world, "obj_waterpipe_bullet", sx, sy, row, dmg, DamageType::Normal);
        if (b) {
            b->spriteName = "spr_waterpipe_bullet";
            b->moveSpeed = speed;
            b->vx = speed;
            b->vy = 0.0f;
            if (targetRow >= 0 && targetRow != row) {
                b->targetRow = targetRow;
                b->targetY = world.GridToWorld(0, targetRow).y - 28.0f;
            } else {
                b->targetRow = -1;
            }
            const float initRot = (speed < 0.0f) ? 3.14159265f : 0.0f;
            SpriteAnimSystem::SetBulletVisualTransform(b->id, initRot, kBulletScale16, kBulletScale16);
        }
    };
    auto findNearestAhead = [&]() -> EnemyBase* {
        EnemyBase* best = nullptr;
        for (const auto& up : world.GetEnemies()) {
            EnemyBase* e = up.get();
            if (!e || e->gridRow != row || !CanWeaponTargetThrow(*e)) continue;
            if (e->gridCol < player.gridCol || e->gridCol > cols + 1) continue;
            if (!best || e->gridCol < best->gridCol) best = e;
        }
        return best;
    };
    auto spawnIceEgg = [&](float sx, float sy) {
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
            world, "obj_iceeggboilerpult_bullet", sx, sy, row, dmg, DamageType::Lobbed);
        if (b) {
            b->spriteName = "spr_iceeggboilerpult_bullet";
            b->Init(sx, sy, tx, rowY + kPlayerFootOffsetY, flight);
        }
    };

    if (id == "long_bao_gun") {
        // objects/obj_long_bao_gun/Other_11.gml: (x + 40, y + 50)
        spawnStraight("obj_xiaolongbao_bullet", weaponX + 40.0f, weaponY + 50.0f, dmg,
                      DamageType::Normal, "spr_xiaolongbao_bullet");
    } else if (id == "star_gun") {
        // objects/obj_star_gun/Other_11.gml: (x + 40, y + 50) & (x + 80, y + 50)
        spawnStraight("obj_xiaolongbao_bullet", weaponX + 40.0f, weaponY + 50.0f, dmg,
                      DamageType::Normal, "spr_stargun_bullet");
        spawnStraight("obj_xiaolongbao_bullet", weaponX + 80.0f, weaponY + 50.0f, dmg,
                      DamageType::Normal, "spr_stargun_bullet");
    } else if (id == "ice_gun") {
        // objects/obj_ice_gun/Other_11.gml: (x + 40, y + 50)
        spawnIce(weaponX + 40.0f, weaponY + 50.0f, dmg);
    } else if (id == "cat_gun") {
        // objects/obj_cat_gun/Other_11.gml: (x + 40, y + 50)
        PlayerCatBullet* b = SpawnTypedBullet<PlayerCatBullet>(
            world, "obj_catgun_bullet", weaponX + 40.0f, weaponY + 50.0f,
            row, 0.0f, DamageType::Normal);
        if (b) {
            b->spriteName = "spr_catgun_bullet";
            b->moveSpeed = 8.0f;
            b->vx = 8.0f;
            b->vy = 0.0f;
        }
    } else if (id == "mighty_gun") {
        // objects/obj_mighty_gun/Other_11.gml: (x + 40 / 80 / 120 / 0, y + 50)
        const float my = weaponY + 50.0f;
        spawnStraight("obj_mightygun_bullet", weaponX + 40.0f, my, dmg, DamageType::Normal,
                      "spr_mightygun_bullet");
        spawnStraight("obj_mightygun_bullet", weaponX + 80.0f, my, dmg, DamageType::Normal,
                      "spr_mightygun_bullet");
        spawnStraight("obj_mightygun_bullet", weaponX + 120.0f, my, dmg, DamageType::Normal,
                      "spr_mightygun_bullet");
        spawnStraight("obj_mightygun_bullet", weaponX, my, dmg, DamageType::Normal,
                      "spr_mightygun_bullet");
    } else if (id == "steel_claw_gun") {
        // objects/obj_steel_claw_gun/Other_11.gml: middle_y = y + 50, x + 60 (boundary row x -= 20)
        const float middleY = weaponY + 50.0f;
        spawnPipe(weaponX + 60.0f, middleY, 8.0f, -1);
        if (row - 1 >= 0) {
            spawnPipe(weaponX + 60.0f, middleY, 8.0f, row - 1);
        } else {
            spawnPipe(weaponX + 40.0f, middleY, 8.0f, -1);
        }
        if (row + 1 < rows) {
            spawnPipe(weaponX + 60.0f, middleY, 8.0f, row + 1);
        } else {
            spawnPipe(weaponX + 40.0f, middleY, 8.0f, -1);
        }
        BattleEventBus::Instance().EmitSfx("snd_shot", 0.6f);
    } else if (id == "bubble_gun") {
        // objects/obj_bubble_gun/Other_11.gml: (x + 50, y + 50), snd_coffee_pot_attack
        const float bx = weaponX + 50.0f;
        const float by = weaponY + 50.0f;
        PlayerBubbleBullet* b = SpawnTypedBullet<PlayerBubbleBullet>(
            world, "obj_coffeepot_bullet", bx, by, row, dmg, DamageType::Pierce);
        if (b) {
            b->spriteName = "spr_coffeepot_bullet";
            b->startX = bx;
            b->rangePx = kBubbleRangePx;
        }
        BattleEventBus::Instance().EmitSfx("snd_coffee_pot_attack", 0.6f);
    } else if (id == "double_water_gun") {
        // objects/obj_double_water_gun/Other_11.gml:
        // forward (x + 40, y + 70, +8), backward (x - 80, y + 60, -8) & (x - 40, y + 60, -8), snd_shot
        spawnPipe(weaponX + 40.0f, weaponY + 70.0f, 8.0f, -1);
        spawnPipe(weaponX - 80.0f, weaponY + 60.0f, -8.0f, -1);
        spawnPipe(weaponX - 40.0f, weaponY + 60.0f, -8.0f, -1);
        BattleEventBus::Instance().EmitSfx("snd_shot", 0.6f);
    } else if (id == "ice_spoon_crossbow") {
        // objects/obj_ice_spoon_crossbow/Other_11.gml: (x, y + 40), snd_throw
        spawnIceEgg(weaponX, weaponY + 40.0f);
        BattleEventBus::Instance().EmitSfx("snd_throw", 0.6f);
    } else if (id == "poseidon_dart_gun") {
        // objects/obj_poseidon_dart_gun/Other_11.gml: (x + 40, y + 50) & (x + 80, y + 50)
        const float dy = weaponY + 50.0f;
        for (int i = 0; i < 2; ++i) {
            const float sx = weaponX + 40.0f + static_cast<float>(i) * 40.0f;
            PlayerHomingDartBullet* b = SpawnTypedBullet<PlayerHomingDartBullet>(
                world, "obj_takoyaki_bullet", sx, dy, row, dmg, DamageType::Normal);
            if (b) {
                b->spriteName = "spr_dart_bullet";
                b->moveSpeed = 10.0f;
                b->vx = 10.0f;
                b->vy = 0.0f;
            }
        }
    } else if (id == "ice_mighty_gun") {
        // objects/obj_ice_mighty_gun/Other_11.gml: (x + 40 / 80 / 120 / 0, y + 50)
        const float my = weaponY + 50.0f;
        spawnIce(weaponX + 40.0f, my, dmg);
        spawnIce(weaponX + 80.0f, my, dmg);
        spawnIce(weaponX + 120.0f, my, dmg);
        spawnIce(weaponX, my, dmg);
    } else if (id == "double_ice_crossbow") {
        // objects/obj_double_ice_crossbow/Other_11.gml: (x, y + 40), snd_throw
        spawnIceEgg(weaponX, weaponY + 40.0f);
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

void BattlePlayerSystem::TickMainWeapon(BattleWorld& world, CardBase& player) {
    const int baseCyc = (hasMainWeapon_ && mainWeapon_.cycle > 0) ? mainWeapon_.cycle : 78;
    const int slowMul = player.isSlowdown ? 2 : 1;
    const int effCycle = std::max(1, baseCyc * slowMul);
    player.originCycle = baseCyc;
    player.cycle = effCycle;

    if (player.isFrozen || player.isMedusaStatue || player.state == CardState::Sleep) {
        return;
    }

    // Even when no main weapon is equipped, upstream obj_player_character/Step_0.gml:68-86
    // checks for an enemy ahead in lane and transitions body state to CARD_STATE.ATTACK.
    const std::string& targetWeaponId = hasMainWeapon_ ? mainWeapon_.id : std::string();
    if (!WeaponHasTargetOnField(world, targetWeaponId, player.gridCol, player.gridRow)) {
        mainAttackTimer_ = 0;
        player.attackTimer = 0;
        player.state = CardState::Idle;
        return;
    }

    const int windup = std::min(effCycle, kWeaponAttackWindupFrames * slowMul);
    ++mainAttackTimer_;
    player.attackTimer = mainAttackTimer_;

    // Upstream obj_double_ice_crossbow/Step_0.gml:68-74 fires 1st ice egg at cycle - 10
    // during windup and 2nd ice egg at cycle completion.
    if (hasMainWeapon_ && mainWeapon_.id == "double_ice_crossbow" &&
        effCycle > 10 * slowMul && mainAttackTimer_ == effCycle - 10 * slowMul) {
        FireMainWeapon(world, player);
        usedWeaponsOrGems_ = true;
    }

    if (mainAttackTimer_ >= effCycle) {
        mainAttackTimer_ = 0;
        player.attackTimer = 0;
        player.state = CardState::Idle;
        if (hasMainWeapon_) {
            FireMainWeapon(world, player);
            usedWeaponsOrGems_ = true;
        }
    } else if (mainAttackTimer_ >= effCycle - windup) {
        player.state = CardState::Attack;
    } else {
        player.state = CardState::Idle;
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
                b->targetY = target.y + kPlayerFootOffsetY;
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
        // Upstream Mouse_53.gml:60 spawns obj_rotating_water_gun at (playerDrawX - 10, playerDrawY - 100);
        // Other_11.gml spawns spr_rotating_water_gun_bullet at (x, y + 45) with _range = 320, _row_range = 2.
        const float weaponX = player.x - 10.0f;
        const float weaponY = (player.y + kPlayerFootOffsetY) - 100.0f;
        PlayerRotatingWaterBullet* visual = SpawnTypedBullet<PlayerRotatingWaterBullet>(
            world, "obj_rotating_water_gun_bullet", weaponX, weaponY + 45.0f,
            row, 0.0f, DamageType::Normal);
        (void)visual;
        for (const auto& up : world.GetEnemies()) {
            EnemyBase* e = up.get();
            if (!e || !e->alive || e->hp <= 0.0f) continue;
            if (std::abs(e->gridRow - row) > 2) continue;
            if (std::fabs(e->x - weaponX) >= 320.0f) continue;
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
                           const uint64_t total = static_cast<uint64_t>(
                               std::max(0, fx.delayTicks) + std::max(0, fx.duration));
                           return age > total;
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
    uint64_t tick,
    float camShakeX,
    float camShakeY,
    float interpPlayerX,
    float interpPlayerY
) const {
    (void)tick;
    const uint64_t now = world.GetBattleTick();

    // Deployed protagonist handheld main weapon (1:1 upstream Mouse_53.gml:35 & obj_*_gun).
    // Note: obj_player_shield, obj_howitzer, obj_enhanced_howitzer, obj_rotating_water_gun all set
    // image_alpha = 0 in Create_0.gml (pure invisible controllers), and water cells spawn a free
    // wooden_plate on Base layer in DeployAt, so no shield/super icons or extra ripples are drawn.
    if (deployed_ && hasMainWeapon_) {
        const CardBase* player = nullptr;
        for (const auto& up : world.GetCards()) {
            if (up && up->id == playerCardId_) {
                player = up.get();
                break;
            }
        }
        if (player && player->alive && player->hp > 0.0f && !player->isMedusaStatue) {
            const float pDepth = 200.0f - static_cast<float>(player->gridRow) * 20.0f;
            const bool hasInterp = (interpPlayerX > -9000.0f && interpPlayerY > -9000.0f);
            const float playerDrawX = (hasInterp ? interpPlayerX : player->x) + camShakeX;
            const float playerDrawY =
                (hasInterp ? interpPlayerY : (player->y + kPlayerFootOffsetY)) + camShakeY;
            const float pAlpha = std::clamp(player->drawAlpha, 0.0f, 1.0f);
            const ColorRGBA pTint = player->isSlowdown
                ? ColorRGBA{0.65f, 0.85f, 1.0f, pAlpha}
                : ColorRGBA{1.0f, 1.0f, 1.0f, pAlpha};

            const std::string mainSpr = ResolveMainWeaponBattleSprite(mainWeapon_);
            // 100% locked to protagonist SpriteAnimSystem frame (0..7 Idle, 8..13 Attack;
            // automatically freezes when frozen and doubles frame hold when slowed).
            int wFrame = std::clamp(static_cast<int>(player->animIndex), 0, 13);
            // Upstream Mouse_53.gml:35 creates main_weapon_inst at (x - 10, y - 100, depth - 1);
            // 11 main weapons use image_xscale = image_yscale = 1.6 in Create_0.gml, while
            // obj_ice_gun/Create_0.gml:1,2,18 explicitly sets 1.8x and y -= 10.
            const bool isIceGun = (mainWeapon_.id == "ice_gun");
            const float weaponScale = isIceGun ? 1.8f : 1.6f;
            const float weaponDrawX = playerDrawX - 10.0f;
            const float weaponDrawY = playerDrawY - (isIceGun ? 110.0f : 100.0f);

            if (sprites && !mainSpr.empty()) {
                if (const SpriteMeta* sm = sprites->FindSprite(mainSpr)) {
                    if (!sm->frames.empty()) {
                        wFrame = std::clamp(wFrame, 0, static_cast<int>(sm->frames.size()) - 1);
                    }
                }
                sprites->DrawSprite(mainSpr, wFrame, weaponDrawX, weaponDrawY,
                                    weaponScale, weaponScale, 0.0f, pTint, pDepth - 1.0f);
            } else if (renderer) {
                SpriteDrawCmd fb{};
                fb.x = weaponDrawX + 18.0f;
                fb.y = weaponDrawY + 42.0f;
                fb.w = 34.0f;
                fb.h = 16.0f;
                fb.color = ColorRGBA::FromU32(0xFFD27DFFu);
                fb.depth = pDepth - 1.0f;
                renderer->Submit(fb);
            }
        }
    }

    // Transient gem effects (laser cannons/beams, bomb blasts, starlight strikes, freeze/slowdown).
    if (sprites) {
        for (const auto& fx : spriteFx_) {
            const uint64_t rawAge = now >= fx.startTick ? now - fx.startTick : 0;
            const uint64_t delay = static_cast<uint64_t>(std::max(0, fx.delayTicks));
            if (rawAge < delay) continue;
            const uint64_t age = rawAge - delay;
            if (age > static_cast<uint64_t>(fx.duration)) continue;
            int frame = 0;
            if (const SpriteMeta* meta = sprites->FindSprite(fx.sprite)) {
                if (!meta->frames.empty()) {
                    const int n = static_cast<int>(meta->frames.size());
                    if (fx.sprite == "spr_laser_gem_effect" && n >= 12) {
                        // obj_laser_gem_effect/Step_0.gml:9-13: frames 0..4 intro, 5..11 loop.
                        const int step = static_cast<int>(age / 5u);
                        frame = (step < 5) ? step : (5 + (step % 7));
                    } else {
                        const int rawFrame = static_cast<int>(
                            age * static_cast<uint64_t>(n) /
                            static_cast<uint64_t>(std::max(1, fx.duration)));
                        frame = std::min(n - 1, rawFrame);
                    }
                    frame = std::clamp(frame, 0, n - 1);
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

    // Main-weapon HUD gem buttons (active gems + auto flame_recover_gem at x=390, y=213+idx*80,
    // matching objects/obj_player_character/Mouse_53.gml:41-45 & obj_flamerecover_gem/Draw_0.gml).
    if (deployed_) {
        const GemRuntime* hoveredGem = nullptr;
        float hoveredCy = 0.0f;
        for (size_t i = 0; i < hudGemIndices_.size(); ++i) {
            const size_t mainIdx = hudGemIndices_[i];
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

            if (text && rt.activeOrdinal >= 0 && rt.activeOrdinal < 3) {
                static const char* const kHotkeys[3] = {"Z", "X", "C"};
                text->DrawTextStyled(kHotkeys[rt.activeOrdinal], cx - 26.0f, cy + 28.0f, 16.0,
                                     0xFFFFF4C8u, 40.0, TextStyleSpec::Button(true),
                                     -503.0f, true, true);
            }

            if (!lastInput.lastWasTouch &&
                lastInput.mouseX >= cx - 32.0f && lastInput.mouseX <= cx + 32.0f &&
                lastInput.mouseY >= cy - 32.0f && lastInput.mouseY <= cy + 32.0f) {
                hoveredGem = &rt;
                hoveredCy = cy;
            }
        }

        if (hoveredGem && renderer && text) {
            std::string tip = hoveredGem->def.description;
            if (hoveredGem->def.id == "flame_recover_gem") {
                if (!tip.empty()) tip += "\n";
                tip += "自动使用";
            } else if (hoveredGem->cooldownTimer > 0) {
                if (!tip.empty()) tip += "\n";
                tip += "正在冷却中";
            }
            if (!tip.empty()) {
                const float boxX = static_cast<float>(kActiveGemAnchorX) + 40.0f;
                const float boxW = 240.0f;
                int lineCount = 1;
                for (char ch : tip) {
                    if (ch == '\n') ++lineCount;
                }
                const float boxH = std::max(56.0f, 26.0f + static_cast<float>(lineCount) * 22.0f);
                SpriteDrawCmd border{};
                border.x = boxX - 2.0f;
                border.y = hoveredCy - boxH * 0.5f - 2.0f;
                border.w = boxW + 4.0f;
                border.h = boxH + 4.0f;
                border.color = ColorRGBA::FromU32(0xFFF38CFFu);
                border.depth = -510.0f;
                renderer->Submit(border);

                SpriteDrawCmd bg{};
                bg.x = boxX;
                bg.y = hoveredCy - boxH * 0.5f;
                bg.w = boxW;
                bg.h = boxH;
                bg.color = ColorRGBA::FromU32(0x323250F2u);
                bg.depth = -511.0f;
                renderer->Submit(bg);

                text->DrawTextStyled(tip, boxX + 10.0f, hoveredCy - boxH * 0.5f + 9.0f,
                                     16.0, 0xFFFFF8E8u, boxW - 20.0f,
                                     TextStyleSpec::Body(false), -512.0f);
            }
        }
    }

    // Opening placement ghost/tip/follower is rendered by FvmGameApp's battle scene
    // (Stage 6B uses spr_place_player_tip + 0.5 alpha ground ghost + pointer preview).
}

} // namespace fvm
