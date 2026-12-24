#include "game/enemies/volcanic/Phase4EnemiesA.h"
#include "game/enemies/volcanic/Phase4BossesA2.h"

#include "game/core/BattleEventBus.h"
#include "game/core/BattleWorld.h"
#include "game/core/BehaviorRegistry.h"

#include <algorithm>
#include <cmath>
#include <string>
#include <utility>
#include <vector>

// Phase 4 Slice A: 58 Regular/Elite Enemies + 18 Multi-Skill BOSSes
// Chapters covered: Delicious Island, Magic Tower Cake, Volcanic Island, Floating/Mouse Train.
// Strictly -std=c++17 -fno-exceptions -Wall -Wextra clean.

namespace fvm {

namespace {

int ClampIndex(int v, int lo, int hi) {
    if (hi < lo) return lo;
    return v < lo ? lo : (v > hi ? hi : v);
}

bool IsWaterCell(const BattleWorld& world, int col, int row) {
    const GridCell* cell = world.GetCell(col, row);
    return cell != nullptr && cell->terrain == TerrainType::Water;
}

bool IsRowWater(const BattleWorld& world, int row) {
    const int cols = world.GetCols();
    for (int c = 0; c < cols; ++c) {
        if (IsWaterCell(world, c, row)) {
            return true;
        }
    }
    return false;
}

bool IsTallBlockerCard(const CardBase& card) {
    return card.cardId == "chocolate_bread" ||
           card.cardId == "pineapple_explosive_bread" ||
           card.cardId == "horseshoe_crab_bread";
}

bool IsWallDefenseCard(const CardBase& card) {
    return card.attackType == AttackType::Defense ||
           card.layer == CardLayer::Overlay ||
           card.maxHp >= 900.0f ||
           card.cardId == "toast_bread" ||
           card.cardId == "chocolate_bread" ||
           card.cardId == "melon_shield" ||
           card.cardId == "pineapple_explosive_bread";
}

// Collects living non-base player cards in a specific lane sorted left-to-right (col 0 -> cols-1).
std::vector<EntityId> CollectRowCardsLeftToRight(BattleWorld& world, int row) {
    std::vector< std::pair<float, EntityId> > found;
    for (const auto& up : world.GetCards()) {
        if (!up || !up->alive || up->hp <= 0.0f) continue;
        if (up->gridRow != row) continue;
        if (up->layer == CardLayer::Base) continue;
        found.emplace_back(up->x, up->id);
    }
    std::sort(found.begin(), found.end(),
              [](const auto& a, const auto& b) { return a.first < b.first; });
    std::vector<EntityId> out;
    out.reserve(found.size());
    for (const auto& kv : found) {
        out.push_back(kv.second);
    }
    return out;
}

std::vector<EntityId> CollectAllNonBaseCards(BattleWorld& world) {
    std::vector<EntityId> out;
    for (const auto& up : world.GetCards()) {
        if (!up || !up->alive || up->hp <= 0.0f) continue;
        if (up->layer == CardLayer::Base) continue;
        out.push_back(up->id);
    }
    return out;
}

// ============================================================================
// 1. StandardLandMouse: normal_mouse, cucumber_normal_mouse, minion_mouse
// ============================================================================
class StandardLandMouse : public EnemyBase {
public:
    StandardLandMouse(const char* idStr, const char* baseSpr, float baseHp, float spd,
                      const char* summonSpr = "")
        : defaultId_(idStr), baseSpr_(baseSpr), summonSpr_(summonSpr),
          baseHp_(baseHp), baseSpeed_(spd) {
        enemyId = defaultId_;
        spriteName = (summonSpr_[0] != '\0') ? summonSpr_ : baseSpr_;
        hp = baseHp_;
        maxHp = baseHp_;
        moveSpeed = baseSpeed_;
    }

    void OnCreate(BattleWorld& world) override {
        EnemyBase::OnCreate(world);
        if (world.FindEnemyDef(enemyId) == nullptr) {
            hp = baseHp_;
            maxHp = baseHp_;
            moveSpeed = baseSpeed_;
        }
        if (!summonSpr_.empty()) {
            spriteName = summonSpr_;
            summonAnimTicks_ = 24;
        } else {
            spriteName = baseSpr_;
        }
    }

    void OnStep(BattleWorld& world) override {
        if (!alive) return;
        if (!world.IsPaused() && summonAnimTicks_ > 0) {
            --summonAnimTicks_;
            if (summonAnimTicks_ == 0) {
                spriteName = baseSpr_;
            }
        }
        EnemyBase::OnStep(world);
    }

private:
    std::string defaultId_;
    std::string baseSpr_;
    std::string summonSpr_;
    float baseHp_ = 100.0f;
    float baseSpeed_ = 0.30f;
    int summonAnimTicks_ = 0;
};

// ============================================================================
// 2. WaveBannerMouse: lambo_mouse, caribbean_mouse (wave herald + lane rally)
// ============================================================================
class WaveBannerMouse : public EnemyBase {
public:
    WaveBannerMouse(const char* idStr, const char* spr, float baseHp)
        : defaultId_(idStr), spr_(spr), baseHp_(baseHp) {
        enemyId = defaultId_;
        spriteName = spr_;
        hp = baseHp_;
        maxHp = baseHp_;
        moveSpeed = 0.45f;
    }

    void OnCreate(BattleWorld& world) override {
        EnemyBase::OnCreate(world);
        if (world.FindEnemyDef(enemyId) == nullptr) {
            hp = baseHp_;
            maxHp = baseHp_;
            moveSpeed = 0.45f;
        }
        spriteName = spr_;
        BattleEventBus::Instance().EmitSfx("snd_mouse_wave_attack", 0.75f);
    }

    void OnStep(BattleWorld& world) override {
        if (!alive) return;
        if (!world.IsPaused() && !isFrozen && !isStun) {
            ++rallyTick_;
            if (rallyTick_ >= 180) {
                rallyTick_ = 0;
                for (const auto& e : world.GetEnemies()) {
                    if (e && e->alive && !e->isBoss && e->gridRow == gridRow &&
                        std::fabs(e->x - x) <= 220.0f) {
                        e->moveSpeedModify = std::max(e->moveSpeedModify, 1.12f);
                    }
                }
            }
        }
        EnemyBase::OnStep(world);
    }

private:
    std::string defaultId_;
    std::string spr_;
    float baseHp_ = 280.0f;
    int rallyTick_ = 0;
};

// ============================================================================
// 3. TreasureTaroMouse: taro_toho_mouse, water_taro_toho_mouse
// ============================================================================
class TreasureTaroMouse : public EnemyBase {
public:
    TreasureTaroMouse(const char* idStr, const char* landSpr, const char* enterSpr,
                      const char* waterSpr, bool aquatic)
        : defaultId_(idStr), landSpr_(landSpr), enterSpr_(enterSpr),
          waterSpr_(waterSpr), aquatic_(aquatic) {
        enemyId = defaultId_;
        spriteName = landSpr_;
        hp = 280.0f;
        maxHp = 280.0f;
        moveSpeed = aquatic_ ? 0.36f : 0.30f;
        feature = aquatic_ ? TargetFeature::Water : TargetFeature::Land;
    }

    void OnCreate(BattleWorld& world) override {
        EnemyBase::OnCreate(world);
        if (world.FindEnemyDef(enemyId) == nullptr) {
            hp = 280.0f;
            maxHp = 280.0f;
            moveSpeed = aquatic_ ? 0.36f : 0.30f;
            feature = aquatic_ ? TargetFeature::Water : TargetFeature::Land;
        }
        spriteName = landSpr_;
    }

    void OnStep(BattleWorld& world) override {
        if (!alive) return;
        if (aquatic_ && !world.IsPaused()) {
            const GridCoord gc = world.WorldToGrid(x, y);
            const bool nowWater = gc.valid && IsWaterCell(world, gc.col, gc.row);
            if (nowWater != inWater_) {
                inWater_ = nowWater;
                transitionTicks_ = 30;
                spriteName = enterSpr_;
                BattleEventBus::Instance().EmitSfx("snd_enter_water", 0.7f);
                BattleEventBus::Instance().EmitVfx("spr_enter_water_effect", x, y + 16.0f, 1.5f, 18);
            } else if (transitionTicks_ > 0) {
                --transitionTicks_;
                if (transitionTicks_ == 0) {
                    spriteName = inWater_ ? waterSpr_ : landSpr_;
                }
            } else {
                spriteName = inWater_ ? waterSpr_ : landSpr_;
            }
        }
        EnemyBase::OnStep(world);
    }

    void OnDie(BattleWorld& world) override {
        // Upstream Destroy_0: guaranteed coin/resource drop on death!
        world.SpawnFlame(x, y - 35.0f, y, 50);
        if (world.NextRandomInt(0, 99) < 25) {
            world.SpawnFlame(x + 18.0f, y - 45.0f, y, 25);
        }
        BattleEventBus::Instance().EmitSfx("snd_flame_collect", 0.75f);
    }

private:
    std::string defaultId_;
    std::string landSpr_;
    std::string enterSpr_;
    std::string waterSpr_;
    bool aquatic_ = false;
    bool inWater_ = false;
    int transitionTicks_ = 0;
};

// ============================================================================
// 4. HelmetLandMouse: football_fan_mouse, iron_pan_mouse, roller_skating_mouse,
//                     apple_football_fan_mouse, egg_iron_pan_mouse
// ============================================================================
class HelmetLandMouse : public EnemyBase {
public:
    HelmetLandMouse(const char* idStr, const char* helmetSpr, const char* bareSpr,
                    float baseTotalHp, float baseHelmetHp, float spd, bool metallic)
        : defaultId_(idStr), helmetSpr_(helmetSpr), bareSpr_(bareSpr),
          baseTotalHp_(baseTotalHp), baseHelmetHp_(baseHelmetHp),
          baseSpeed_(spd), metallic_(metallic) {
        enemyId = defaultId_;
        spriteName = helmetSpr_;
        helmetMaxHp = baseHelmetHp_;
        helmetHp = baseHelmetHp_;
        hp = std::max(10.0f, baseTotalHp_ - baseHelmetHp_);
        maxHp = hp;
        moveSpeed = baseSpeed_;
    }

    void OnCreate(BattleWorld& world) override {
        EnemyBase::OnCreate(world);
        if (world.FindEnemyDef(enemyId) != nullptr && hp > 0.0f) {
            const float total = hp;
            const float ratio = std::clamp(baseHelmetHp_ / std::max(1.0f, baseTotalHp_), 0.1f, 0.92f);
            helmetMaxHp = total * ratio;
            helmetHp = helmetMaxHp;
            hp = std::max(10.0f, total - helmetMaxHp);
            maxHp = hp;
        } else {
            helmetMaxHp = baseHelmetHp_;
            helmetHp = baseHelmetHp_;
            hp = std::max(10.0f, baseTotalHp_ - baseHelmetHp_);
            maxHp = hp;
            moveSpeed = baseSpeed_;
        }
        spriteName = helmetSpr_;
    }

    float OnTakeDamage(BattleWorld& world, float amount, DamageType type) override {
        const bool hadHelmet = (helmetHp > 0.0f);
        const float dealt = EnemyBase::OnTakeDamage(world, amount, type);
        if (dealt > 0.0f) {
            if (hadHelmet && helmetHp > 0.0f) {
                BattleEventBus::Instance().EmitSfx(metallic_ ? "snd_hit3" : "snd_hit2", 0.65f);
            } else if (hadHelmet && helmetHp <= 0.0f) {
                spriteName = bareSpr_;
                BattleEventBus::Instance().EmitSfx("snd_hit1", 0.75f);
            }
        }
        return dealt;
    }

    void OnStep(BattleWorld& world) override {
        if (!alive) return;
        spriteName = (helmetHp > 0.0f) ? helmetSpr_ : bareSpr_;
        EnemyBase::OnStep(world);
    }

private:
    std::string defaultId_;
    std::string helmetSpr_;
    std::string bareSpr_;
    float baseTotalHp_ = 280.0f;
    float baseHelmetHp_ = 180.0f;
    float baseSpeed_ = 0.30f;
    bool metallic_ = false;
};

// ============================================================================
// 5. ShieldLandladyMouse: landlady_mouse, shy_landlady_mouse
// ============================================================================
class ShieldLandladyMouse : public EnemyBase {
public:
    ShieldLandladyMouse(const char* idStr, const char* shieldSpr, const char* bareSpr,
                        float bodyHp, float doorShieldHp)
        : defaultId_(idStr), shieldSpr_(shieldSpr), bareSpr_(bareSpr),
          bodyHp_(bodyHp), doorShieldHp_(doorShieldHp) {
        enemyId = defaultId_;
        spriteName = shieldSpr_;
        hp = bodyHp_;
        maxHp = bodyHp_;
        shieldHp = doorShieldHp_;
        shieldMaxHp = doorShieldHp_;
        moveSpeed = 0.30f;
    }

    void OnCreate(BattleWorld& world) override {
        EnemyBase::OnCreate(world);
        if (world.FindEnemyDef(enemyId) == nullptr) {
            hp = bodyHp_;
            maxHp = bodyHp_;
            shieldHp = doorShieldHp_;
            shieldMaxHp = doorShieldHp_;
        }
        spriteName = (shieldHp > 0.0f) ? shieldSpr_ : bareSpr_;
    }

    float OnTakeDamage(BattleWorld& world, float amount, DamageType type) override {
        if (type == DamageType::Normal && shieldHp > 0.0f) {
            BattleEventBus::Instance().EmitSfx("snd_hit2", 0.7f);
        }
        const float dealt = EnemyBase::OnTakeDamage(world, amount, type);
        spriteName = (shieldHp > 0.0f) ? shieldSpr_ : bareSpr_;
        return dealt;
    }

    void OnStep(BattleWorld& world) override {
        if (!alive) return;
        spriteName = (shieldHp > 0.0f) ? shieldSpr_ : bareSpr_;
        EnemyBase::OnStep(world);
    }

private:
    std::string defaultId_;
    std::string shieldSpr_;
    std::string bareSpr_;
    float bodyHp_ = 100.0f;
    float doorShieldHp_ = 560.0f;
};

// ============================================================================
// 6. WallnutRageZombieMouse: zombie_with_wallnut (enrages when wallnut breaks)
// ============================================================================
class WallnutRageZombieMouse : public EnemyBase {
public:
    WallnutRageZombieMouse() {
        enemyId = "zombie_with_wallnut";
        spriteName = "spr_zombie_with_wallnut_shield";
        hp = 200.0f;
        maxHp = 200.0f;
        shieldHp = 300.0f;
        shieldMaxHp = 300.0f;
        moveSpeed = 0.36f;
        atkCycle = 36;
    }

    void OnCreate(BattleWorld& world) override {
        EnemyBase::OnCreate(world);
        if (world.FindEnemyDef(enemyId) == nullptr) {
            hp = 200.0f;
            maxHp = 200.0f;
            shieldHp = 300.0f;
            shieldMaxHp = 300.0f;
            moveSpeed = 0.36f;
        }
        spriteName = "spr_zombie_with_wallnut_shield";
    }

    void OnStep(BattleWorld& world) override {
        if (!alive) return;
        if (!world.IsPaused() && !enraged_ && shieldHp <= 0.0f && hp > 0.0f) {
            enraged_ = true;
            dropTicks_ = 40;
            spriteName = "spr_zombie_with_wallnut_drop";
            moveSpeed = 0.90f;
            atkCycle = 18;
            flashValue = 180.0f;
            BattleEventBus::Instance().EmitSfx("snd_hit2", 0.8f);
        }
        if (!world.IsPaused() && dropTicks_ > 0) {
            --dropTicks_;
            if (dropTicks_ == 0) {
                spriteName = "spr_zombie_with_wallnut";
            }
            return;
        }
        if (enraged_ && dropTicks_ == 0) {
            spriteName = "spr_zombie_with_wallnut";
        }
        EnemyBase::OnStep(world);
    }

private:
    bool enraged_ = false;
    int dropTicks_ = 0;
};

// ============================================================================
// 7. RepairmanLadderMouse: repairman_mouse (places ladder to vault defense)
// ============================================================================
class RepairmanLadderMouse : public EnemyBase {
public:
    RepairmanLadderMouse() {
        enemyId = "repairman_mouse";
        spriteName = "spr_repairman_mouse_shield";
        hp = 100.0f;
        maxHp = 100.0f;
        shieldHp = 80.0f;
        shieldMaxHp = 80.0f;
        moveSpeed = 0.60f;
    }

    void OnCreate(BattleWorld& world) override {
        EnemyBase::OnCreate(world);
        if (world.FindEnemyDef(enemyId) == nullptr) {
            hp = 100.0f;
            maxHp = 100.0f;
            shieldHp = 80.0f;
            shieldMaxHp = 80.0f;
            moveSpeed = 0.60f;
        }
        spriteName = "spr_repairman_mouse_shield";
    }

    void OnStep(BattleWorld& world) override {
        if (!alive) return;
        if (!world.IsPaused() && !isFrozen && !isStun) {
            if (placingTicks_ > 0) {
                --placingTicks_;
                if (placingTicks_ == 0 || shieldHp <= 0.0f) {
                    if (shieldHp > 0.0f) {
                        if (GridCell* cell = world.GetCellMutable(targetLadderCol_, gridRow)) {
                            cell->hasLadder = true;
                        }
                        x -= kGridCellSizeX * 1.05f;
                        placed_ = true;
                        shieldHp = 0.0f;
                        BattleEventBus::Instance().EmitSfx("snd_place2", 0.8f);
                    }
                    moveSpeed = 0.30f;
                    spriteName = "spr_repairman_mouse";
                    state = EnemyState::Normal;
                }
                return;
            }

            if (shieldHp <= 0.0f) {
                moveSpeed = 0.30f;
                spriteName = "spr_repairman_mouse";
            } else {
                moveSpeed = 0.60f;
                spriteName = "spr_repairman_mouse_shield";
                if (!placed_) {
                    const GridCoord gc = world.WorldToGrid(x - 28.0f, y);
                    if (gc.valid) {
                        const GridCell* cell = world.GetCell(gc.col, gridRow);
                        CardBase* front = world.FindFrontmostCardInCell(gc.col, gridRow);
                        if (front && front->alive && IsWallDefenseCard(*front)) {
                            if (cell && cell->hasLadder) {
                                // Climb existing ladder directly
                                x -= kGridCellSizeX * 1.05f;
                            } else {
                                placingTicks_ = 30;
                                targetLadderCol_ = gc.col;
                                spriteName = "spr_repairman_mouse_place";
                                state = EnemyState::Acting;
                                return;
                            }
                        }
                    }
                }
            }
        }
        EnemyBase::OnStep(world);
    }

private:
    bool placed_ = false;
    int placingTicks_ = 0;
    int targetLadderCol_ = -1;
};

// ============================================================================
// 8. AmphibiousMouse: paper_boat, cucumber_paper_boat, duck, tropical_fish,
//                     apple_duck, egg_tropical_fish, butterfly, assault,
//                     submarine, thug_submarine, kof_submarine
// ============================================================================
struct AmphibiousSpec {
    const char* id;
    const char* basePrefix; // e.g. "spr_duck_mouse"
    float totalHp;
    float helmetHp;
    float shieldHp;
    float speed;
    float atk;
    float range;
    bool ashProof;
    bool hasEnterArmorVariant; // _enter_helmet or _enter_shield exists
    bool ambushSpawn;          // assault_mouse emerges directly in water!
};

class AmphibiousMouse : public EnemyBase {
public:
    explicit AmphibiousMouse(const AmphibiousSpec& spec) : spec_(spec) {
        enemyId = spec_.id;
        feature = TargetFeature::Water;
        ashProof = spec_.ashProof;
        moveSpeed = spec_.speed;
        atk = spec_.atk;
        attackRange = spec_.range;
        if (spec_.helmetHp > 0.0f) {
            helmetMaxHp = spec_.helmetHp;
            helmetHp = spec_.helmetHp;
            hp = std::max(10.0f, spec_.totalHp - spec_.helmetHp);
            maxHp = hp;
        } else {
            hp = spec_.totalHp;
            maxHp = spec_.totalHp;
        }
        shieldMaxHp = spec_.shieldHp;
        shieldHp = spec_.shieldHp;
        spriteName = ComposeSprite(false, false);
    }

    void OnCreate(BattleWorld& world) override {
        EnemyBase::OnCreate(world);
        feature = TargetFeature::Water;
        ashProof = spec_.ashProof;
        if (world.FindEnemyDef(enemyId) != nullptr && hp > 0.0f) {
            if (spec_.helmetHp > 0.0f) {
                const float total = hp;
                const float ratio = std::clamp(spec_.helmetHp / std::max(1.0f, spec_.totalHp), 0.1f, 0.92f);
                helmetMaxHp = total * ratio;
                helmetHp = helmetMaxHp;
                hp = std::max(10.0f, total - helmetMaxHp);
                maxHp = hp;
            }
            if (spec_.shieldHp > 0.0f && shieldHp <= 0.0f) {
                shieldHp = spec_.shieldHp;
                shieldMaxHp = spec_.shieldHp;
            }
        } else {
            moveSpeed = spec_.speed;
            atk = spec_.atk;
            attackRange = spec_.range;
        }

        if (spec_.ambushSpawn && IsRowWater(world, gridRow) && world.GetCols() >= 7) {
            const int ambushCol = world.NextRandomInt(5, std::min(7, world.GetCols() - 1));
            const float ambushX = world.GridToWorld(ambushCol, gridRow).x;
            if (x > world.GridToWorld(world.GetCols() - 1, gridRow).x) {
                x = ambushX;
            }
            inWater_ = IsWaterCell(world, ambushCol, gridRow);
            transitionTicks_ = 36;
            spriteName = std::string(spec_.basePrefix) + "_appear";
            BattleEventBus::Instance().EmitSfx("snd_enter_water", 0.8f);
            BattleEventBus::Instance().EmitVfx("spr_enter_water_effect", x, y + 16.0f, 1.7f, 20);
        } else {
            const GridCoord gc = world.WorldToGrid(x, y);
            inWater_ = gc.valid && IsWaterCell(world, gc.col, gc.row);
            spriteName = ComposeSprite(inWater_, false);
        }
    }

    float OnTakeDamage(BattleWorld& world, float amount, DamageType type) override {
        if (type == DamageType::Normal && shieldHp > 0.0f) {
            BattleEventBus::Instance().EmitSfx("snd_hit2", 0.7f);
        }
        return EnemyBase::OnTakeDamage(world, amount, type);
    }

    void OnStep(BattleWorld& world) override {
        if (!alive) return;
        if (!world.IsPaused()) {
            const GridCoord gc = world.WorldToGrid(x, y);
            const bool nowWater = gc.valid && IsWaterCell(world, gc.col, gc.row);
            if (!spec_.ambushSpawn && nowWater != inWater_) {
                inWater_ = nowWater;
                transitionTicks_ = 32;
                spriteName = ComposeSprite(inWater_, true);
                BattleEventBus::Instance().EmitSfx("snd_enter_water", 0.7f);
                BattleEventBus::Instance().EmitVfx("spr_enter_water_effect", x, y + 16.0f, 1.5f, 18);
            } else if (transitionTicks_ > 0) {
                --transitionTicks_;
                if (transitionTicks_ == 0) {
                    spriteName = ComposeSprite(inWater_, false);
                }
            } else {
                inWater_ = nowWater;
                spriteName = ComposeSprite(inWater_, false);
            }
        }
        EnemyBase::OnStep(world);
    }

private:
    std::string ComposeSprite(bool inWater, bool entering) const {
        const std::string p(spec_.basePrefix);
        const bool hasHelm = (helmetHp > 0.0f);
        const bool hasShld = (shieldHp > 0.0f);
        if (entering) {
            if (spec_.ambushSpawn) {
                return p + "_appear";
            }
            if (spec_.hasEnterArmorVariant) {
                if (hasHelm) return p + "_enter_helmet";
                if (hasShld) return p + "_enter_shield";
            }
            return p + "_enter";
        }
        if (inWater) {
            if (hasHelm) return p + "_helmet";
            if (hasShld) return p + "_shield";
            return p;
        }
        if (hasHelm) return p + "_land_helmet";
        if (hasShld) return p + "_land_shield";
        return p + "_land";
    }

    AmphibiousSpec spec_;
    bool inWater_ = false;
    int transitionTicks_ = 0;
};

// ============================================================================
// 9. Phase4VaultingMouse: tangerine_skateboard_mouse, orange_prince_mouse,
//                         soar_mouse, jet_mouse
// ============================================================================
class Phase4VaultingMouse : public EnemyBase {
public:
    Phase4VaultingMouse(const char* idStr, const char* activeSpr, const char* postSpr,
                        float baseHp, float fastSpeed, float postSpeed,
                        bool repeatable, bool aquatic)
        : defaultId_(idStr), activeSpr_(activeSpr), postSpr_(postSpr),
          baseHp_(baseHp), fastSpeed_(fastSpeed), postSpeed_(postSpeed),
          repeatable_(repeatable), aquatic_(aquatic) {
        enemyId = defaultId_;
        spriteName = activeSpr_;
        hp = baseHp_;
        maxHp = baseHp_;
        moveSpeed = fastSpeed_;
        feature = aquatic_ ? TargetFeature::Water : TargetFeature::Land;
    }

    void OnCreate(BattleWorld& world) override {
        EnemyBase::OnCreate(world);
        if (world.FindEnemyDef(enemyId) == nullptr) {
            hp = baseHp_;
            maxHp = baseHp_;
            moveSpeed = fastSpeed_;
            feature = aquatic_ ? TargetFeature::Water : TargetFeature::Land;
        }
        spriteName = activeSpr_;
    }

    void OnStep(BattleWorld& world) override {
        if (!alive) return;
        if (!world.IsPaused() && !isFrozen && !isStun && !isScare) {
            if (aquatic_ && !hasVaulted_) {
                ++introTicks_;
                if (introTicks_ == 36) {
                    spriteName = "spr_orange_prince_mouse_frog";
                    BattleEventBus::Instance().EmitSfx("snd_enter_water", 0.7f);
                }
            }
            if (vaultCooldown_ > 0) {
                --vaultCooldown_;
            }
            if ((repeatable_ || !hasVaulted_) && vaultCooldown_ == 0) {
                const GridCoord gc = world.WorldToGrid(x - 24.0f, y);
                if (gc.valid) {
                    CardBase* front = world.FindFrontmostCardInCell(gc.col, gridRow);
                    if (front && front->alive && front->layer != CardLayer::Base) {
                        if (!repeatable_ && IsTallBlockerCard(*front)) {
                            // Blocked by tall defense! Loses skateboard/frog without vaulting over.
                            hasVaulted_ = true;
                            moveSpeed = postSpeed_;
                            spriteName = postSpr_;
                            BattleEventBus::Instance().EmitSfx("snd_hit2", 0.75f);
                        } else {
                            x -= kGridCellSizeX * 1.15f;
                            hasVaulted_ = true;
                            vaultCooldown_ = repeatable_ ? 36 : 0;
                            if (!repeatable_) {
                                moveSpeed = postSpeed_;
                                spriteName = postSpr_;
                            }
                            state = EnemyState::Normal;
                            targetCardId = kInvalidEntityId;
                            BattleEventBus::Instance().EmitSfx("snd_card_lift", 0.65f);
                            return;
                        }
                    }
                }
            }
            if (aquatic_ && hasVaulted_) {
                const GridCoord gc = world.WorldToGrid(x, y);
                const bool inWater = gc.valid && IsWaterCell(world, gc.col, gc.row);
                spriteName = inWater ? "spr_orange_prince_mouse" : "spr_orange_prince_mouse_land";
            }
        }
        EnemyBase::OnStep(world);
    }

private:
    std::string defaultId_;
    std::string activeSpr_;
    std::string postSpr_;
    float baseHp_ = 249.0f;
    float fastSpeed_ = 0.90f;
    float postSpeed_ = 0.30f;
    bool repeatable_ = false;
    bool aquatic_ = false;
    bool hasVaulted_ = false;
    int vaultCooldown_ = 0;
    int introTicks_ = 0;
};

// ============================================================================
// 10. RowboatRammerMouse: rowboat_mouse, dragon_boat_mouse, flagship_mouse
//     ("快进慢退，秒杀卡片" + freeze/chill/stun/ash immunity)
// ============================================================================
class RowboatRammerMouse : public EnemyBase {
public:
    RowboatRammerMouse(const char* idStr, const char* appearSpr, const char* normalSpr,
                       float baseHp, float fwdSpeed, float backSpeed, bool spawnsEscort)
        : defaultId_(idStr), appearSpr_(appearSpr), normalSpr_(normalSpr),
          baseHp_(baseHp), fwdSpeed_(fwdSpeed), backSpeed_(backSpeed),
          spawnsEscort_(spawnsEscort) {
        enemyId = defaultId_;
        spriteName = appearSpr_;
        hp = baseHp_;
        maxHp = baseHp_;
        moveSpeed = fwdSpeed_;
        atk = 2000.0f;
        atkCycle = 1;
        attackRange = 120.0f;
        ashProof = true;
        feature = TargetFeature::Water;
    }

    void OnCreate(BattleWorld& world) override {
        EnemyBase::OnCreate(world);
        ashProof = true;
        feature = TargetFeature::Water;
        atk = 2000.0f;
        atkCycle = 1;
        attackRange = 120.0f;
        if (world.FindEnemyDef(enemyId) == nullptr) {
            hp = baseHp_;
            maxHp = baseHp_;
        }
        moveSpeed = fwdSpeed_;
        state = EnemyState::Appear;
        spriteName = appearSpr_;
        appearTimer_ = 0;
        cycleTimer_ = 0;
        if (world.GetCols() >= 8) {
            const float targetX = world.GridToWorld(7, gridRow).x + 10.0f;
            if (x > targetX) {
                x = targetX;
            }
        }
        BattleEventBus::Instance().EmitSfx("snd_enter_water", 0.85f);
    }

    void OnStep(BattleWorld& world) override {
        if (!alive || world.IsPaused()) return;
        // Upstream Step_2.gml: rowboat/dragon_boat/flagship clear freeze, chill, and stun!
        frozenTimer = 0;
        isFrozen = false;
        iceTimer = 0;
        isSlowdown = false;
        stunTimer = 0;
        isStun = false;

        if (hp <= 0.0f) {
            EnemyBase::OnStep(world);
            return;
        }

        if (state == EnemyState::Appear) {
            ++appearTimer_;
            if (flashValue > 0.0f) flashValue = std::max(0.0f, flashValue - 10.0f);
            if (appearTimer_ >= 75) {
                state = EnemyState::Normal;
                spriteName = normalSpr_;
                moveSpeed = fwdSpeed_;
            }
            return;
        }

        ++cycleTimer_;
        if (spawnsEscort_ && cycleTimer_ == 240) {
            world.SpawnEnemy("cucumber_paper_boat_mouse", gridRow, x + 55.0f, 1.0f);
        }

        // 380 frames forward surge, then 210 frames slow tactical retreat (clamped inside board)
        if (cycleTimer_ < 380) {
            moveSpeed = fwdSpeed_;
            EnemyBase::OnStep(world);
        } else if (cycleTimer_ < 380 + 210) {
            if (flashValue > 0.0f) flashValue = std::max(0.0f, flashValue - 10.0f);
            const float maxRightX = world.GridToWorld(std::max(0, world.GetCols() - 1), gridRow).x + 20.0f;
            x = std::min(maxRightX, x + backSpeed_);
            const GridCoord gc = world.WorldToGrid(x, y);
            gridCol = gc.col;
            gridRow = gc.row;
        } else {
            cycleTimer_ = 0;
            state = EnemyState::Normal;
            moveSpeed = fwdSpeed_;
        }
    }

private:
    std::string defaultId_;
    std::string appearSpr_;
    std::string normalSpr_;
    float baseHp_ = 1200.0f;
    float fwdSpeed_ = 0.45f;
    float backSpeed_ = 0.36f;
    bool spawnsEscort_ = false;
    int appearTimer_ = 0;
    int cycleTimer_ = 0;
};

// ============================================================================
// 11. CrusherTruckMouse: garbage_track_mouse (chill/freeze immune card crusher)
// ============================================================================
class CrusherTruckMouse : public EnemyBase {
public:
    CrusherTruckMouse() {
        enemyId = "garbage_track_mouse";
        spriteName = "spr_garbage_track_mouse";
        hp = 640.0f;
        maxHp = 640.0f;
        moveSpeed = 0.55f;
        atk = 2000.0f;
        atkCycle = 1;
        attackRange = 90.0f;
    }

    void OnCreate(BattleWorld& world) override {
        EnemyBase::OnCreate(world);
        if (world.FindEnemyDef(enemyId) == nullptr) {
            hp = 640.0f;
            maxHp = 640.0f;
            moveSpeed = 0.55f;
        }
        atk = 2000.0f;
        atkCycle = 1;
        spriteName = "spr_garbage_track_mouse";
    }

    void OnStep(BattleWorld& world) override {
        if (!alive || world.IsPaused()) return;
        // Upstream Step_2.gml: vehicles ignore freeze and slow!
        frozenTimer = 0;
        isFrozen = false;
        iceTimer = 0;
        isSlowdown = false;
        EnemyBase::OnStep(world);
    }
};

// ============================================================================
// 12. CatapultVehicleMouse: engineering_vehicle_mouse, hazelnut_cannon_mouse,
//                           landmine_vehicle_mouse
//     Parks on right column bombarding backmost card in lane; crushes forward when clear!
// ============================================================================
class CatapultVehicleMouse : public EnemyBase {
public:
    CatapultVehicleMouse(const char* idStr, const char* moveSpr, const char* idleSpr,
                         float baseHp, float lobDamage)
        : defaultId_(idStr), moveSpr_(moveSpr), idleSpr_(idleSpr),
          baseHp_(baseHp), lobDamage_(lobDamage) {
        enemyId = defaultId_;
        spriteName = moveSpr_;
        hp = baseHp_;
        maxHp = baseHp_;
        moveSpeed = 0.60f;
        atk = 2000.0f;
        atkCycle = 1;
    }

    void OnCreate(BattleWorld& world) override {
        EnemyBase::OnCreate(world);
        if (world.FindEnemyDef(enemyId) == nullptr) {
            hp = baseHp_;
            maxHp = baseHp_;
            moveSpeed = 0.60f;
        }
        atk = 2000.0f;
        atkCycle = 1;
        state = EnemyState::Appear;
        spriteName = moveSpr_;
        lobTimer_ = 120;
    }

    void OnStep(BattleWorld& world) override {
        if (!alive || world.IsPaused()) return;
        if (hp <= 0.0f) {
            spriteName = idleSpr_;
            EnemyBase::OnStep(world);
            return;
        }

        // Drive onto the right edge of the grid first
        const float parkX = world.GridToWorld(std::max(0, world.GetCols() - 1), gridRow).x + 28.0f;
        if (state == EnemyState::Appear) {
            if (!isFrozen && !isStun) {
                const float spd = isSlowdown ? moveSpeed * 0.5f : moveSpeed;
                x -= spd;
                if (x <= parkX) {
                    state = EnemyState::Normal;
                    spriteName = idleSpr_;
                }
            }
            if (flashValue > 0.0f) flashValue = std::max(0.0f, flashValue - 10.0f);
            if (iceTimer > 0) { --iceTimer; isSlowdown = true; } else { isSlowdown = false; }
            if (frozenTimer > 0) { --frozenTimer; isFrozen = true; } else { isFrozen = false; }
            if (stunTimer > 0) { --stunTimer; isStun = true; } else { isStun = false; }
            return;
        }

        // Check for backmost (leftmost) non-base card in this row ahead of the vehicle
        std::vector<EntityId> rowCards = CollectRowCardsLeftToRight(world, gridRow);
        EntityId backTargetId = kInvalidEntityId;
        for (EntityId cid : rowCards) {
            CardBase* c = world.FindCard(cid);
            if (c && c->x < x - 45.0f) {
                backTargetId = cid;
                break;
            }
        }

        if (backTargetId != kInvalidEntityId && shotsFired_ < 8) {
            // Parked bombardment mode
            if (iceTimer > 0) { --iceTimer; isSlowdown = true; } else { isSlowdown = false; }
            if (frozenTimer > 0) { --frozenTimer; isFrozen = true; } else { isFrozen = false; }
            if (stunTimer > 0) { --stunTimer; isStun = true; } else { isStun = false; }
            if (flashValue > 0.0f) flashValue = std::max(0.0f, flashValue - 10.0f);
            if (isFrozen || isStun) return;

            spriteName = idleSpr_;
            ++lobTimer_;
            const int period = isSlowdown ? 420 : 240;
            if (lobTimer_ >= period) {
                lobTimer_ = 0;
                ++shotsFired_;
                if (CardBase* target = world.FindCard(backTargetId)) {
                    BattleEventBus::Instance().EmitSfx("snd_throw", 0.75f);
                    BattleEventBus::Instance().EmitVfx("spr_engineer_bullet_effect",
                                                       target->x, target->y, 1.4f, 20);
                    target->OnDamaged(world, lobDamage_);
                }
            }
            return;
        }

        // No backline cards (or ammo exhausted): roll forward and crush remaining cards!
        spriteName = moveSpr_;
        EnemyBase::OnStep(world);
    }

private:
    std::string defaultId_;
    std::string moveSpr_;
    std::string idleSpr_;
    float baseHp_ = 420.0f;
    float lobDamage_ = 10.0f;
    int lobTimer_ = 0;
    int shotsFired_ = 0;
};

// ============================================================================
// 13. TunnelingDiggerMouse: mole, dentist_mouse, sawblade_mouse
//     Tunnels underground to col 0, surfaces dizzy, then chews defenses from behind!
// ============================================================================
class TunnelingDiggerMouse : public EnemyBase {
public:
    TunnelingDiggerMouse(const char* idStr, const char* basePrefix,
                         float baseHp, float backSpeed, float biteAtk)
        : defaultId_(idStr), prefix_(basePrefix),
          baseHp_(baseHp), backSpeed_(backSpeed), biteAtk_(biteAtk) {
        enemyId = defaultId_;
        spriteName = std::string(prefix_) + "_dig";
        hp = baseHp_;
        maxHp = baseHp_;
        moveSpeed = 0.90f;
        atk = biteAtk_;
        feature = TargetFeature::Underground;
        state = EnemyState::Dig;
    }

    void OnCreate(BattleWorld& world) override {
        EnemyBase::OnCreate(world);
        if (world.FindEnemyDef(enemyId) == nullptr) {
            hp = baseHp_;
            maxHp = baseHp_;
        }
        atk = std::max(atk, biteAtk_);
        feature = TargetFeature::Underground;
        state = EnemyState::Dig;
        spriteName = prefix_ + "_dig";
        phaseTicks_ = 0;
    }

    float OnTakeDamage(BattleWorld& world, float amount, DamageType type) override {
        if (state == EnemyState::Dig &&
            (type == DamageType::Normal || type == DamageType::Ice)) {
            return 0.0f; // Underground immunity to straight projectiles
        }
        return EnemyBase::OnTakeDamage(world, amount, type);
    }

    void OnStep(BattleWorld& world) override {
        if (!alive || world.IsPaused()) return;

        if (iceTimer > 0) { --iceTimer; isSlowdown = true; } else { isSlowdown = false; }
        if (frozenTimer > 0) { --frozenTimer; isFrozen = true; } else { isFrozen = false; }
        if (stunTimer > 0) { --stunTimer; isStun = true; } else { isStun = false; }
        if (scareTimer > 0) { --scareTimer; isScare = true; } else { isScare = false; }
        if (flashValue > 0.0f) flashValue = std::max(0.0f, flashValue - 10.0f);

        if (hp <= 0.0f) {
            spriteName = prefix_;
            state = EnemyState::Dead;
            return;
        }
        if (isFrozen || isStun || isScare) return;

        const float surfaceX = kGridOffsetX + 16.0f; // Safely inside col 0 (above defeat boundary!)
        if (state == EnemyState::Dig) {
            const float digSpd = isSlowdown ? 0.45f : 0.90f;
            x -= digSpd;
            if (x <= surfaceX) {
                x = surfaceX;
                state = EnemyState::Appear;
                feature = TargetFeature::Land;
                spriteName = prefix_ + "_appear";
                phaseTicks_ = 0;
                BattleEventBus::Instance().EmitSfx("snd_place1", 0.7f);
            }
        } else if (state == EnemyState::Appear) {
            ++phaseTicks_;
            if (phaseTicks_ >= 42) {
                state = EnemyState::Acting;
                spriteName = prefix_ + "_stun";
                phaseTicks_ = 0;
            }
        } else if (state == EnemyState::Acting) {
            ++phaseTicks_;
            if (phaseTicks_ >= 78) {
                state = EnemyState::Normal;
                spriteName = prefix_;
                phaseTicks_ = 0;
                attackTimer = 0;
            }
        } else {
            // Surfacing complete: walk RIGHTWARDS chewing player cards from behind!
            spriteName = prefix_;
            CardBase* rearTarget = nullptr;
            for (const auto& c : world.GetCards()) {
                if (!c || !c->alive || c->hp <= 0.0f || c->gridRow != gridRow) continue;
                const float dx = c->x - x;
                if (dx >= -24.0f && dx <= 76.0f) {
                    if (rearTarget == nullptr || c->x < rearTarget->x ||
                        (c->x == rearTarget->x && c->layer > rearTarget->layer)) {
                        rearTarget = c.get();
                    }
                }
            }
            if (rearTarget != nullptr) {
                state = EnemyState::Attack;
                ++attackTimer;
                const int curCycle = isSlowdown ? atkCycle * 2 : atkCycle;
                if (attackTimer >= std::max(1, curCycle)) {
                    attackTimer = 0;
                    if (!rearTarget->invincible) {
                        rearTarget->OnDamaged(world, atk);
                        BattleEventBus::Instance().EmitSfx("snd_chomp1", 0.6f);
                    }
                }
            } else {
                state = EnemyState::Normal;
                const float walkSpd = isSlowdown ? backSpeed_ * 0.5f : backSpeed_;
                x += walkSpd;
                const float rightExitX = kGridOffsetX +
                    static_cast<float>(std::max(1, world.GetCols())) * kGridCellSizeX + 45.0f;
                if (x >= rightExitX) {
                    alive = false; // Exited right side after raiding backline (matches PvZ/FVM digger)
                    return;
                }
            }
        }

        const GridCoord gc = world.WorldToGrid(x, y);
        gridCol = gc.col;
        gridRow = gc.row;
    }

private:
    std::string defaultId_;
    std::string prefix_;
    float baseHp_ = 100.0f;
    float backSpeed_ = 0.22f;
    float biteAtk_ = 10.0f;
    int phaseTicks_ = 0;
};

// ============================================================================
// 14. GliderAirMouse: glider_mouse, waste_flying_mouse, airbrone_explosive_mouse
// ============================================================================
class GliderAirMouse : public EnemyBase {
public:
    GliderAirMouse(const char* idStr, const char* prefix, float baseHp,
                   float airRigHp, bool ashImmune, bool explosiveLanding)
        : defaultId_(idStr), prefix_(prefix), baseHp_(baseHp),
          airRigMax_(airRigHp), ashImmune_(ashImmune), explosiveLanding_(explosiveLanding) {
        enemyId = defaultId_;
        spriteName = std::string(prefix_) + "_air";
        hp = baseHp_;
        maxHp = baseHp_;
        moveSpeed = 0.72f;
        feature = TargetFeature::Air;
        ashProof = ashImmune_;
        airRigRemaining_ = airRigMax_;
    }

    void OnCreate(BattleWorld& world) override {
        EnemyBase::OnCreate(world);
        if (world.FindEnemyDef(enemyId) == nullptr) {
            hp = baseHp_;
            maxHp = baseHp_;
        }
        // Keep upstream total HP in hp (not double-counted by shieldHp) and track air rig durability.
        shieldHp = 0.0f;
        shieldMaxHp = 0.0f;
        airRigRemaining_ = airRigMax_;
        ashProof = ashImmune_;
        feature = TargetFeature::Air;
        state = EnemyState::Appear;
        moveSpeed = 0.72f;
        spriteName = prefix_ + "_air";
        dropTicks_ = 0;
    }

    float OnTakeDamage(BattleWorld& world, float amount, DamageType type) override {
        const float dealt = EnemyBase::OnTakeDamage(world, amount, type);
        if (dealt > 0.0f && state == EnemyState::Appear) {
            airRigRemaining_ -= dealt;
            if (airRigRemaining_ <= 0.0f && hp > 0.0f) {
                BeginDrop(world);
            }
        }
        return dealt;
    }

    void OnStep(BattleWorld& world) override {
        if (!alive || world.IsPaused()) return;

        if (hp <= 0.0f) {
            spriteName = prefix_ + "_land";
            EnemyBase::OnStep(world);
            return;
        }

        if (state == EnemyState::Appear) {
            if (iceTimer > 0) { --iceTimer; isSlowdown = true; } else { isSlowdown = false; }
            if (frozenTimer > 0) { --frozenTimer; isFrozen = true; } else { isFrozen = false; }
            if (stunTimer > 0) { --stunTimer; isStun = true; } else { isStun = false; }
            if (flashValue > 0.0f) flashValue = std::max(0.0f, flashValue - 10.0f);
            if (isFrozen || isStun) return;

            const float spd = (isSlowdown ? moveSpeed * 0.5f : moveSpeed) * moveSpeedModify;
            x -= spd;
            const GridCoord gc = world.WorldToGrid(x, y);
            gridCol = gc.col;
            gridRow = gc.row;
            if (x <= kGridOffsetX + 150.0f) {
                BeginDrop(world);
            }
            return;
        }

        if (state == EnemyState::Acting) {
            if (flashValue > 0.0f) flashValue = std::max(0.0f, flashValue - 10.0f);
            ++dropTicks_;
            if (dropTicks_ >= 36) {
                state = EnemyState::Normal;
                feature = TargetFeature::Land;
                moveSpeed = 0.36f;
                spriteName = prefix_ + "_land";
                if (explosiveLanding_) {
                    const GridCoord gc = world.WorldToGrid(x, y);
                    if (gc.valid) {
                        if (CardBase* c = world.FindFrontmostCardInCell(gc.col, gridRow)) {
                            if (!c->invincible) {
                                c->OnDamaged(world, 150.0f);
                            }
                        }
                    }
                    BattleEventBus::Instance().EmitSfx("snd_bullet_explode", 0.8f);
                    BattleEventBus::Instance().EmitVfx("spr_coke_bomb_explode", x, y, 1.3f, 20);
                }
            }
            return;
        }

        spriteName = prefix_ + "_land";
        EnemyBase::OnStep(world);
    }

private:
    void BeginDrop(BattleWorld& /*world*/) {
        state = EnemyState::Acting;
        feature = TargetFeature::Land;
        spriteName = prefix_ + "_drop";
        dropTicks_ = 0;
    }

    std::string defaultId_;
    std::string prefix_;
    float baseHp_ = 150.0f;
    float airRigMax_ = 10.0f;
    float airRigRemaining_ = 10.0f;
    bool ashImmune_ = false;
    bool explosiveLanding_ = false;
    int dropTicks_ = 0;
};

// ============================================================================
// 15. BatThiefMouse: bat_mouse (swoops down on an occupied cell and steals card!)
// ============================================================================
class BatThiefMouse : public EnemyBase {
public:
    BatThiefMouse() {
        enemyId = "bat_mouse";
        spriteName = "spr_bat_mouse";
        hp = 800.0f;
        maxHp = 800.0f;
        moveSpeed = 0.0f;
        feature = TargetFeature::Air;
    }

    void OnCreate(BattleWorld& world) override {
        EnemyBase::OnCreate(world);
        if (world.FindEnemyDef(enemyId) == nullptr) {
            hp = 800.0f;
            maxHp = 800.0f;
        }
        spriteName = "spr_bat_mouse";
        moveSpeed = 0.0f;
        feature = TargetFeature::Air;
        state = EnemyState::Appear;
        hoverTicks_ = 0;

        // Pick a random occupied player card cell to abduct
        std::vector<EntityId> candidates = CollectAllNonBaseCards(world);
        if (!candidates.empty()) {
            const int idx = world.NextRandomInt(0, static_cast<int>(candidates.size()) - 1);
            if (CardBase* c = world.FindCard(candidates[static_cast<size_t>(idx)])) {
                targetCol_ = c->gridCol;
                targetRow_ = c->gridRow;
                gridCol = targetCol_;
                gridRow = targetRow_;
                x = c->x;
                targetY_ = c->y - 12.0f;
                y = targetY_ - 220.0f;
                BattleEventBus::Instance().EmitVfx("spr_bat_mouse_target", c->x, c->y, 1.6f, 60);
                return;
            }
        }
        // Fallback if board has no cards yet: walk normally in current lane
        noTargetFallback_ = true;
        feature = TargetFeature::Land;
        state = EnemyState::Normal;
        moveSpeed = 0.42f;
    }

    void OnStep(BattleWorld& world) override {
        if (!alive || world.IsPaused()) return;
        if (noTargetFallback_) {
            EnemyBase::OnStep(world);
            return;
        }

        if (iceTimer > 0) { --iceTimer; isSlowdown = true; } else { isSlowdown = false; }
        if (frozenTimer > 0) { --frozenTimer; isFrozen = true; } else { isFrozen = false; }
        if (stunTimer > 0) { --stunTimer; isStun = true; } else { isStun = false; }
        if (flashValue > 0.0f) flashValue = std::max(0.0f, flashValue - 10.0f);
        if (hp <= 0.0f) {
            state = EnemyState::Dead;
            return;
        }
        if (isFrozen || isStun) return;

        ++hoverTicks_;
        if (state == EnemyState::Appear) {
            if (y < targetY_) {
                y = std::min(targetY_, y + 8.0f);
            } else {
                // Landed on target cell: ground towers can now shoot it to rescue the card!
                feature = TargetFeature::Land;
            }
            if (hoverTicks_ >= (isSlowdown ? 340 : 220)) {
                state = EnemyState::Acting;
                hoverTicks_ = 0;
            }
        } else if (state == EnemyState::Acting) {
            if (hoverTicks_ == 24) {
                CardBase* stolen = world.FindFrontmostCardInCell(targetCol_, targetRow_);
                if (stolen && stolen->alive && !stolen->invincible && stolen->layer != CardLayer::Base) {
                    stolen->OnDamaged(world, 9999.0f);
                    BattleEventBus::Instance().EmitSfx("snd_card_lift", 0.85f);
                }
                feature = TargetFeature::Air;
            }
            if (hoverTicks_ >= 24) {
                y -= 12.0f;
                if (y <= -140.0f) {
                    alive = false;
                }
            }
        }
    }

private:
    int targetCol_ = 0;
    int targetRow_ = 0;
    float targetY_ = 260.0f;
    int hoverTicks_ = 0;
    bool noTargetFallback_ = false;
};

// ============================================================================
// 16. BombThrowerMouse: penguin_mouse, water_penguin_mouse, arson_mouse
// ============================================================================
class BombThrowerMouse : public EnemyBase {
public:
    BombThrowerMouse(const char* idStr, float baseHp, float spd, bool isArson, bool isAquatic)
        : defaultId_(idStr), baseHp_(baseHp), baseSpeed_(spd),
          isArson_(isArson), isAquatic_(isAquatic) {
        enemyId = defaultId_;
        hp = baseHp_;
        maxHp = baseHp_;
        moveSpeed = baseSpeed_;
        feature = isAquatic_ ? TargetFeature::Water : TargetFeature::Land;
        spriteName = InitialSprite();
    }

    void OnCreate(BattleWorld& world) override {
        EnemyBase::OnCreate(world);
        if (world.FindEnemyDef(enemyId) == nullptr) {
            hp = baseHp_;
            maxHp = baseHp_;
            moveSpeed = baseSpeed_;
            feature = isAquatic_ ? TargetFeature::Water : TargetFeature::Land;
        }
        spriteName = InitialSprite();
        throwCountdown_ = 300;
        thrown_ = false;
        windupTicks_ = 0;
    }

    void OnStep(BattleWorld& world) override {
        if (!alive) return;
        if (!world.IsPaused() && !isFrozen && !isStun && hp > 0.0f) {
            const GridCoord gc = world.WorldToGrid(x, y);
            const bool inWater = isAquatic_ && gc.valid && IsWaterCell(world, gc.col, gc.row);

            if (windupTicks_ > 0) {
                --windupTicks_;
                if (windupTicks_ == 18) {
                    ExecuteBombThrow(world);
                }
                if (windupTicks_ == 0) {
                    thrown_ = true;
                    if (isArson_) {
                        moveSpeed = 0.30f;
                        spriteName = "spr_arson_mouse";
                    } else if (isAquatic_) {
                        spriteName = inWater ? "spr_water_penguin_mouse" : "spr_water_penguin_mouse_land";
                    } else {
                        spriteName = "spr_penguin_mouse";
                    }
                }
                return;
            }

            if (!thrown_) {
                --throwCountdown_;
                if ((throwCountdown_ <= 0 || state == EnemyState::Attack) && gc.col <= 8 && gc.col >= 0) {
                    windupTicks_ = isArson_ ? 54 : 36;
                    if (isArson_) {
                        spriteName = "spr_arson_mouse_throw";
                    } else if (isAquatic_) {
                        spriteName = "spr_water_penguin_mouse_throw";
                    } else {
                        spriteName = "spr_penguin_mouse_throw";
                    }
                    return;
                }
            } else if (isAquatic_) {
                spriteName = inWater ? "spr_water_penguin_mouse" : "spr_water_penguin_mouse_land";
            }
        }
        EnemyBase::OnStep(world);
    }

private:
    std::string InitialSprite() const {
        if (isArson_) return "spr_arson_mouse_bomb";
        if (isAquatic_) return "spr_water_penguin_mouse_land";
        return "spr_penguin_mouse_bomb";
    }

    void ExecuteBombThrow(BattleWorld& world) {
        std::vector<EntityId> rowCards = CollectRowCardsLeftToRight(world, gridRow);
        int targetCol = 0;
        if (!rowCards.empty()) {
            if (CardBase* first = world.FindCard(rowCards.front())) {
                targetCol = first->gridCol;
            }
        }
        const WorldPos impactPos = world.GridToWorld(targetCol, gridRow);

        if (isArson_) {
            // Upstream arson_mouse: 3x3 explosive fire bomb (900 damage)
            std::vector<EntityId> victims;
            for (const auto& c : world.GetCards()) {
                if (!c || !c->alive || c->hp <= 0.0f) continue;
                if (std::abs(c->gridCol - targetCol) <= 1 &&
                    std::abs(c->gridRow - gridRow) <= 1) {
                    victims.push_back(c->id);
                }
            }
            for (EntityId vid : victims) {
                if (CardBase* c = world.FindCard(vid)) {
                    c->OnDamaged(world, 900.0f);
                }
            }
            BattleEventBus::Instance().EmitSfx("snd_coke_bomb_explode", 0.9f);
            BattleEventBus::Instance().EmitVfx("spr_arson_mouse_bullet_effect",
                                               impactPos.x, impactPos.y, 1.8f, 26);
        } else {
            // Penguin ice bomb: chills and freezes target cell cards!
            std::vector<EntityId> victims;
            for (const auto& c : world.GetCards()) {
                if (!c || !c->alive || c->hp <= 0.0f) continue;
                if (c->gridCol == targetCol && c->gridRow == gridRow) {
                    victims.push_back(c->id);
                }
            }
            for (EntityId vid : victims) {
                if (CardBase* c = world.FindCard(vid)) {
                    c->OnDamaged(world, 10.0f);
                    c->frozenTimer = std::max(c->frozenTimer, 240);
                    c->isFrozen = true;
                    c->iceTimer = std::max(c->iceTimer, 600);
                    c->isSlowdown = true;
                }
            }
            BattleEventBus::Instance().EmitSfx("snd_mouse_frozen", 0.8f);
            BattleEventBus::Instance().EmitVfx("spr_freeze_gem_effect",
                                               impactPos.x, impactPos.y, 1.5f, 24);
        }
    }

    std::string defaultId_;
    float baseHp_ = 170.0f;
    float baseSpeed_ = 0.60f;
    bool isArson_ = false;
    bool isAquatic_ = false;
    int throwCountdown_ = 300;
    int windupTicks_ = 0;
    bool thrown_ = false;
};

// ============================================================================
// 17. DodgingDancerMouse: non_mainstream_mouse (breakdance dodges straight shots!)
// ============================================================================
class DodgingDancerMouse : public EnemyBase {
public:
    DodgingDancerMouse() {
        enemyId = "non_mainstream_mouse";
        spriteName = "spr_non_mainstream_mouse";
        hp = 660.0f;
        maxHp = 660.0f;
        moveSpeed = 0.60f;
    }

    void OnCreate(BattleWorld& world) override {
        EnemyBase::OnCreate(world);
        if (world.FindEnemyDef(enemyId) == nullptr) {
            hp = 660.0f;
            maxHp = 660.0f;
            moveSpeed = 0.60f;
        }
        spriteName = "spr_non_mainstream_mouse";
    }

    float OnTakeDamage(BattleWorld& world, float amount, DamageType type) override {
        if (type == DamageType::Normal && !isFrozen && !isStun && state != EnemyState::Attack) {
            if (danceTicks_ > 0) {
                return 0.0f; // Actively dodging while dancing!
            }
            if (danceCooldown_ <= 0 && hp > 0.0f) {
                static const char* kDanceSprs[3] = {
                    "spr_non_mainstream_mouse_dance_1",
                    "spr_non_mainstream_mouse_dance_2",
                    "spr_non_mainstream_mouse_dance_3",
                };
                danceTicks_ = 84;
                spriteName = kDanceSprs[world.NextRandomInt(0, 2)];
                return 0.0f;
            }
        }
        return EnemyBase::OnTakeDamage(world, amount, type);
    }

    void OnStep(BattleWorld& world) override {
        if (!alive) return;
        if (!world.IsPaused() && !isFrozen && !isStun) {
            if (danceTicks_ > 0) {
                --danceTicks_;
                if (flashValue > 0.0f) flashValue = std::max(0.0f, flashValue - 10.0f);
                if (danceTicks_ == 0) {
                    spriteName = "spr_non_mainstream_mouse";
                    danceCooldown_ = isSlowdown ? 240 : 120;
                }
                return;
            }
            if (danceCooldown_ > 0) {
                --danceCooldown_;
            }
        }
        EnemyBase::OnStep(world);
    }

private:
    int danceTicks_ = 0;
    int danceCooldown_ = 0;
};

// ============================================================================
// 18. HealerBardMouse: flute_mouse (+200), priest_mouse (+300), pope_mouse (+600)
// ============================================================================
class HealerBardMouse : public EnemyBase {
public:
    HealerBardMouse(const char* idStr, const char* walkSpr, const char* performSpr,
                    float baseHp, float healAmount)
        : defaultId_(idStr), walkSpr_(walkSpr), performSpr_(performSpr),
          baseHp_(baseHp), healAmount_(healAmount) {
        enemyId = defaultId_;
        spriteName = walkSpr_;
        hp = baseHp_;
        maxHp = baseHp_;
        moveSpeed = 0.30f;
    }

    void OnCreate(BattleWorld& world) override {
        EnemyBase::OnCreate(world);
        if (world.FindEnemyDef(enemyId) == nullptr) {
            hp = baseHp_;
            maxHp = baseHp_;
            moveSpeed = 0.30f;
        }
        spriteName = walkSpr_;
        performTimer_ = 220;
        performAnimTicks_ = 0;
    }

    void OnStep(BattleWorld& world) override {
        if (!alive) return;
        if (!world.IsPaused() && !isFrozen && !isStun && hp > 0.0f) {
            if (performAnimTicks_ > 0) {
                --performAnimTicks_;
                if (flashValue > 0.0f) flashValue = std::max(0.0f, flashValue - 10.0f);
                if (performAnimTicks_ == 1) {
                    for (const auto& ally : world.GetEnemies()) {
                        if (ally && ally->alive && ally->hp > 0.0f) {
                            if (!ally->isBoss && ally->maxHp < healAmount_) {
                                ally->maxHp = healAmount_;
                            }
                            ally->hp = std::min(ally->maxHp, ally->hp + healAmount_);
                        }
                    }
                    BattleEventBus::Instance().EmitVfx("spr_flute_mouse_effect", x, y - 36.0f, 1.7f, 28);
                    BattleEventBus::Instance().EmitVfx("spr_card_heal_effect", x, y - 20.0f, 1.5f, 22);
                }
                if (performAnimTicks_ == 0) {
                    spriteName = walkSpr_;
                    performTimer_ = 0;
                }
                return;
            }

            ++performTimer_;
            if (performTimer_ >= 420) {
                performAnimTicks_ = 72;
                spriteName = performSpr_;
                return;
            }
        }
        EnemyBase::OnStep(world);
    }

private:
    std::string defaultId_;
    std::string walkSpr_;
    std::string performSpr_;
    float baseHp_ = 1200.0f;
    float healAmount_ = 200.0f;
    int performTimer_ = 220;
    int performAnimTicks_ = 0;
};

// ============================================================================
// 19. GiantSmashMouse: giant_mouse, panda_mouse (throws imp), wrestler_mouse (throws imp)
// ============================================================================
class GiantSmashMouse : public EnemyBase {
public:
    GiantSmashMouse(const char* idStr, const char* carrySpr, const char* throwSpr,
                    const char* postSpr, float baseHp, bool throwsImp)
        : defaultId_(idStr), carrySpr_(carrySpr), throwSpr_(throwSpr),
          postSpr_(postSpr), baseHp_(baseHp), throwsImp_(throwsImp) {
        enemyId = defaultId_;
        spriteName = carrySpr_;
        hp = baseHp_;
        maxHp = baseHp_;
        atk = 900.0f;
        atkCycle = 108;
        attackRange = 120.0f;
        moveSpeed = 0.27f;
        ashProof = true;
        giantType = true;
    }

    void OnCreate(BattleWorld& world) override {
        EnemyBase::OnCreate(world);
        ashProof = true;
        giantType = true;
        if (world.FindEnemyDef(enemyId) == nullptr) {
            hp = baseHp_;
            maxHp = baseHp_;
            atk = 900.0f;
            atkCycle = 108;
            attackRange = 120.0f;
            moveSpeed = 0.27f;
        }
        spriteName = carrySpr_;
        impThrown_ = false;
        throwAnimTicks_ = 0;
    }

    void OnStep(BattleWorld& world) override {
        if (!alive) return;
        if (!world.IsPaused() && !isFrozen && !isStun && !isScare && hp > 0.0f) {
            if (throwAnimTicks_ > 0) {
                --throwAnimTicks_;
                if (throwAnimTicks_ == 20) {
                    const int landCol = ClampIndex(world.NextRandomInt(2, 3), 0, std::max(0, world.GetCols() - 1));
                    const float landX = world.GridToWorld(landCol, gridRow).x;
                    world.SpawnEnemy("cucumber_normal_mouse", gridRow, landX, 1.0f);
                    BattleEventBus::Instance().EmitSfx("snd_throw", 0.85f);
                }
                if (throwAnimTicks_ == 0) {
                    spriteName = postSpr_;
                }
                return;
            }

            const GridCoord gc = world.WorldToGrid(x, y);
            if (throwsImp_ && !impThrown_ && hp <= maxHp * 0.5f && gc.col > 3) {
                impThrown_ = true;
                throwAnimTicks_ = 44;
                spriteName = throwSpr_;
                return;
            }
        }
        EnemyBase::OnStep(world);
    }

private:
    std::string defaultId_;
    std::string carrySpr_;
    std::string throwSpr_;
    std::string postSpr_;
    float baseHp_ = 1800.0f;
    bool throwsImp_ = false;
    bool impThrown_ = false;
    int throwAnimTicks_ = 0;
};

// ============================================================================
// 20. CanJumperMouse: can_mouse (explosive boost jump when blasted or blocked!)
// ============================================================================
class CanJumperMouse : public EnemyBase {
public:
    CanJumperMouse() {
        enemyId = "can_mouse";
        spriteName = "spr_can_mouse_with_can";
        hp = 800.0f;
        maxHp = 800.0f;
        moveSpeed = 0.30f;
    }

    void OnCreate(BattleWorld& world) override {
        EnemyBase::OnCreate(world);
        if (world.FindEnemyDef(enemyId) == nullptr) {
            hp = 800.0f;
            maxHp = 800.0f;
            moveSpeed = 0.30f;
        }
        spriteName = "spr_can_mouse_with_can";
    }

    float OnTakeDamage(BattleWorld& world, float amount, DamageType type) override {
        if (!canUsed_ && (type == DamageType::Ash || type == DamageType::Fire || amount >= 180.0f)) {
            // Blast propels can_mouse forward while absorbing half the shock!
            const float reduced = EnemyBase::OnTakeDamage(world, amount * 0.45f, DamageType::Normal);
            if (hp > 0.0f) {
                TriggerCanJump();
            }
            return reduced;
        }
        return EnemyBase::OnTakeDamage(world, amount, type);
    }

    void OnStep(BattleWorld& world) override {
        if (!alive) return;
        if (!world.IsPaused() && !isFrozen && !isStun && hp > 0.0f) {
            if (jumpTicks_ > 0) {
                --jumpTicks_;
                x = std::max(kGridOffsetX + 20.0f, x - 3.6f);
                if (jumpTicks_ == 0) {
                    spriteName = "spr_can_mouse";
                    state = EnemyState::Normal;
                    targetCardId = kInvalidEntityId;
                }
                const GridCoord gc = world.WorldToGrid(x, y);
                gridCol = gc.col;
                gridRow = gc.row;
                return;
            }
            if (!canUsed_ && state == EnemyState::Attack) {
                TriggerCanJump();
                return;
            }
        }
        EnemyBase::OnStep(world);
    }

private:
    void TriggerCanJump() {
        canUsed_ = true;
        jumpTicks_ = 48;
        spriteName = "spr_can_mouse_drop";
        BattleEventBus::Instance().EmitSfx("snd_bullet_explode", 0.75f);
    }

    bool canUsed_ = false;
    int jumpTicks_ = 0;
};

// ============================================================================
// 21. CrossSummonerMouse: warrior_mouse, naruto_mouse
//     Dashes into lane at 1.20 speed, strikes, and summons 4-way cross squad!
// ============================================================================
class CrossSummonerMouse : public EnemyBase {
public:
    CrossSummonerMouse(const char* idStr, const char* walkSpr, const char* summonSpr,
                       float baseHp, float dashStrikeDmg)
        : defaultId_(idStr), walkSpr_(walkSpr), summonSpr_(summonSpr),
          baseHp_(baseHp), dashStrikeDmg_(dashStrikeDmg) {
        enemyId = defaultId_;
        spriteName = summonSpr_;
        hp = baseHp_;
        maxHp = baseHp_;
        moveSpeed = 1.20f;
    }

    void OnCreate(BattleWorld& world) override {
        EnemyBase::OnCreate(world);
        if (world.FindEnemyDef(enemyId) == nullptr) {
            hp = baseHp_;
            maxHp = baseHp_;
        }
        dashing_ = true;
        moveSpeed = 1.20f;
        spriteName = summonSpr_;
        dashTicks_ = 0;
        summonCooldown_ = 480;
        castingTicks_ = 0;
    }

    void OnStep(BattleWorld& world) override {
        if (!alive) return;
        if (!world.IsPaused() && !isFrozen && !isStun && hp > 0.0f) {
            if (dashing_) {
                ++dashTicks_;
                if (state == EnemyState::Attack || dashTicks_ >= 240) {
                    dashing_ = false;
                    moveSpeed = 0.27f;
                    if (CardBase* target = world.FindCard(targetCardId)) {
                        if (target->alive && !target->invincible) {
                            target->OnDamaged(world, dashStrikeDmg_);
                        }
                    }
                    castingTicks_ = 48;
                    spriteName = summonSpr_;
                    return;
                }
            } else if (castingTicks_ > 0) {
                --castingTicks_;
                if (castingTicks_ == 1) {
                    SpawnCrossSquad(world);
                }
                if (castingTicks_ == 0) {
                    spriteName = walkSpr_;
                    summonCooldown_ = 540;
                }
                return;
            } else {
                if (summonCooldown_ > 0) {
                    --summonCooldown_;
                } else {
                    castingTicks_ = 48;
                    spriteName = summonSpr_;
                    return;
                }
            }
        }
        EnemyBase::OnStep(world);
    }

private:
    void SpawnCrossSquad(BattleWorld& world) {
        const float leftX = std::max(kGridOffsetX + 35.0f, x - 90.0f);
        const float rightX = x + 90.0f;
        world.SpawnEnemy("minion_mouse", gridRow, leftX, 1.0f);
        world.SpawnEnemy("minion_mouse", gridRow, rightX, 1.0f);
        if (gridRow > 0 && !IsRowWater(world, gridRow - 1)) {
            world.SpawnEnemy("minion_mouse", gridRow - 1, x, 1.0f);
        }
        if (gridRow + 1 < world.GetRows() && !IsRowWater(world, gridRow + 1)) {
            world.SpawnEnemy("minion_mouse", gridRow + 1, x, 1.0f);
        }
        BattleEventBus::Instance().EmitSfx("snd_mouse_wave_attack", 0.75f);
    }

    std::string defaultId_;
    std::string walkSpr_;
    std::string summonSpr_;
    float baseHp_ = 720.0f;
    float dashStrikeDmg_ = 20.0f;
    bool dashing_ = true;
    int dashTicks_ = 0;
    int summonCooldown_ = 480;
    int castingTicks_ = 0;
};

// ============================================================================
// Concrete 58 Regular/Elite Subclasses (zero-arg constructible for FVM_REGISTER_ENEMY)
// ============================================================================
class NormalMouse final : public StandardLandMouse {
public: NormalMouse() : StandardLandMouse("normal_mouse", "spr_normal_mouse", 100.0f, 0.30f) {}
};
class CucumberNormalMouse final : public StandardLandMouse {
public: CucumberNormalMouse() : StandardLandMouse("cucumber_normal_mouse", "spr_cucumber_normal_mouse", 180.0f, 0.30f) {}
};
class MinionMouse final : public StandardLandMouse {
public: MinionMouse() : StandardLandMouse("minion_mouse", "spr_minion_mouse", 100.0f, 0.30f, "spr_minion_mouse_summon") {}
};

class LamboMouse final : public WaveBannerMouse {
public: LamboMouse() : WaveBannerMouse("lambo_mouse", "spr_lambo_mouse", 280.0f) {}
};
class CaribbeanMouse final : public WaveBannerMouse {
public: CaribbeanMouse() : WaveBannerMouse("caribbean_mouse", "spr_caribbean_mouse", 810.0f) {}
};

class TaroTohoMouse final : public TreasureTaroMouse {
public: TaroTohoMouse() : TreasureTaroMouse("taro_toho_mouse", "spr_taro_toho_mouse", "", "", false) {}
};
class WaterTaroTohoMouse final : public TreasureTaroMouse {
public: WaterTaroTohoMouse() : TreasureTaroMouse("water_taro_toho_mouse", "spr_water_taro_toho_mouse_land", "spr_water_taro_toho_mouse_enter", "spr_water_taro_toho_mouse", true) {}
};

class FootballFanMouse final : public HelmetLandMouse {
public: FootballFanMouse() : HelmetLandMouse("football_fan_mouse", "spr_football_fan_mouse_helmet", "spr_football_fan_mouse", 280.0f, 180.0f, 0.30f, false) {}
};
class IronPanMouse final : public HelmetLandMouse {
public: IronPanMouse() : HelmetLandMouse("iron_pan_mouse", "spr_iron_pan_mouse_helmet", "spr_iron_pan_mouse", 660.0f, 560.0f, 0.30f, true) {}
};
class RollerSkatingMouse final : public HelmetLandMouse {
public: RollerSkatingMouse() : HelmetLandMouse("roller_skating_mouse", "spr_roller_skating_mouse_helmet", "spr_roller_skating_mouse", 810.0f, 710.0f, 0.60f, true) {}
};
class AppleFootballFanMouse final : public HelmetLandMouse {
public: AppleFootballFanMouse() : HelmetLandMouse("apple_football_fan_mouse", "spr_apple_football_fan_mouse_helmet", "spr_apple_football_fan_mouse", 400.0f, 220.0f, 0.30f, false) {}
};
class EggIronPanMouse final : public HelmetLandMouse {
public: EggIronPanMouse() : HelmetLandMouse("egg_iron_pan_mouse", "spr_egg_iron_pan_mouse_helmet", "spr_egg_iron_pan_mouse", 798.0f, 618.0f, 0.30f, true) {}
};

class LandladyMouse final : public ShieldLandladyMouse {
public: LandladyMouse() : ShieldLandladyMouse("landlady_mouse", "spr_landlady_mouse_shield", "spr_landlady_mouse", 100.0f, 560.0f) {}
};
class ShyLandladyMouse final : public ShieldLandladyMouse {
public: ShyLandladyMouse() : ShieldLandladyMouse("shy_landlady_mouse", "spr_shy_landlady_mouse_shield", "spr_shy_landlady_mouse", 400.0f, 1000.0f) {}
};

class PaperBoatMouse final : public AmphibiousMouse {
public: PaperBoatMouse() : AmphibiousMouse({"paper_boat_mouse", "spr_paper_boat_mouse", 100.0f, 0.0f, 0.0f, 0.36f, 10.0f, 90.0f, false, false, false}) {}
};
class CucumberPaperBoatMouse final : public AmphibiousMouse {
public: CucumberPaperBoatMouse() : AmphibiousMouse({"cucumber_paper_boat_mouse", "spr_cucumber_paper_boat_mouse", 180.0f, 0.0f, 0.0f, 0.36f, 10.0f, 90.0f, false, false, false}) {}
};
class DuckMouse final : public AmphibiousMouse {
public: DuckMouse() : AmphibiousMouse({"duck_mouse", "spr_duck_mouse", 280.0f, 180.0f, 0.0f, 0.36f, 10.0f, 90.0f, false, true, false}) {}
};
class TropicalFishMouse final : public AmphibiousMouse {
public: TropicalFishMouse() : AmphibiousMouse({"tropical_fish_mouse", "spr_tropical_fish_mouse", 660.0f, 560.0f, 0.0f, 0.36f, 10.0f, 90.0f, false, true, false}) {}
};
class AppleDuckMouse final : public AmphibiousMouse {
public: AppleDuckMouse() : AmphibiousMouse({"apple_duck_mouse", "spr_apple_duck_mouse", 400.0f, 220.0f, 0.0f, 0.36f, 10.0f, 90.0f, false, true, false}) {}
};
class EggTropicalFishMouse final : public AmphibiousMouse {
public: EggTropicalFishMouse() : AmphibiousMouse({"egg_tropical_fish_mouse", "spr_egg_tropical_fish_mouse", 798.0f, 618.0f, 0.0f, 0.36f, 10.0f, 90.0f, false, true, false}) {}
};
class ButterflyMouse final : public AmphibiousMouse {
public: ButterflyMouse() : AmphibiousMouse({"butterfly_mouse", "spr_butterfly_mouse", 100.0f, 0.0f, 560.0f, 0.36f, 10.0f, 90.0f, false, true, false}) {}
};
class AssaultMouse final : public AmphibiousMouse {
public: AssaultMouse() : AmphibiousMouse({"assault_mouse", "spr_assault_mouse", 280.0f, 180.0f, 0.0f, 0.30f, 10.0f, 90.0f, false, false, true}) {}
};
class SubmarineMouse final : public AmphibiousMouse {
public: SubmarineMouse() : AmphibiousMouse({"submarine_mouse", "spr_submarine_mouse", 1900.0f, 0.0f, 0.0f, 0.72f, 20.0f, 120.0f, true, false, false}) {}
};
class ThugSubmarineMouse final : public AmphibiousMouse {
public: ThugSubmarineMouse() : AmphibiousMouse({"thug_submarine_mouse", "spr_thug_submarine_mouse", 1500.0f, 0.0f, 0.0f, 0.72f, 30.0f, 120.0f, true, false, false}) {}
};
class KofSubmarineMouse final : public AmphibiousMouse {
public: KofSubmarineMouse() : AmphibiousMouse({"kof_submarine_mouse", "spr_kof_submarine_mouse", 3000.0f, 0.0f, 0.0f, 0.72f, 50.0f, 120.0f, true, false, false}) {}
};

class TangerineSkateboardMouse final : public Phase4VaultingMouse {
public: TangerineSkateboardMouse() : Phase4VaultingMouse("tangerine_skateboard_mouse", "spr_tangerine_skateboard_mouse_skate", "spr_tangerine_skateboard_mouse", 249.0f, 0.90f, 0.30f, false, false) {}
};
class OrangePrinceMouse final : public Phase4VaultingMouse {
public: OrangePrinceMouse() : Phase4VaultingMouse("orange_prince_mouse", "spr_orange_prince_mouse_enter", "spr_orange_prince_mouse", 340.0f, 2.25f, 0.30f, false, true) {}
};
class SoarMouse final : public Phase4VaultingMouse {
public: SoarMouse() : Phase4VaultingMouse("soar_mouse", "spr_soar_mouse", "spr_soar_mouse", 500.0f, 0.90f, 0.90f, true, false) {}
};
class JetMouse final : public Phase4VaultingMouse {
public: JetMouse() : Phase4VaultingMouse("jet_mouse", "spr_jet_mouse", "spr_jet_mouse", 1190.0f, 0.90f, 0.90f, true, false) {}
};

class RowboatMouse final : public RowboatRammerMouse {
public: RowboatMouse() : RowboatRammerMouse("rowboat_mouse", "spr_rowboat_mouse_appear", "spr_rowboat_mouse", 1200.0f, 0.45f, 0.36f, false) {}
};
class DragonBoatMouse final : public RowboatRammerMouse {
public: DragonBoatMouse() : RowboatRammerMouse("dragon_boat_mouse", "spr_dragon_boat_mouse_appear", "spr_dragon_boat_mouse", 1800.0f, 0.60f, 0.45f, false) {}
};
class FlagshipMouse final : public RowboatRammerMouse {
public: FlagshipMouse() : RowboatRammerMouse("flagship_mouse", "spr_flagship_mouse_appear", "spr_flagship_mouse", 5400.0f, 0.60f, 0.45f, true) {}
};

class EngineeringVehicleMouse final : public CatapultVehicleMouse {
public: EngineeringVehicleMouse() : CatapultVehicleMouse("engineering_vehicle_mouse", "spr_engineering_vehicle_mouse_move", "spr_engineering_vehicle_mouse", 420.0f, 10.0f) {}
};
class HazelnutCannonMouse final : public CatapultVehicleMouse {
public: HazelnutCannonMouse() : CatapultVehicleMouse("hazelnut_cannon_mouse", "spr_hazelnut_cannon_mouse_move", "spr_hazelnut_cannon_mouse", 720.0f, 20.0f) {}
};
class LandmineVehicleMouse final : public CatapultVehicleMouse {
public: LandmineVehicleMouse() : CatapultVehicleMouse("landmine_vehicle_mouse", "spr_landmine_vehicle_mouse_move", "spr_landmine_vehicle_mouse", 1220.0f, 50.0f) {}
};

class MoleMouse final : public TunnelingDiggerMouse {
public: MoleMouse() : TunnelingDiggerMouse("mole", "spr_mole", 100.0f, 0.22f, 10.0f) {}
};
class DentistMouse final : public TunnelingDiggerMouse {
public: DentistMouse() : TunnelingDiggerMouse("dentist_mouse", "spr_dentist_mouse", 250.0f, 0.26f, 14.0f) {}
};
class SawbladeMouse final : public TunnelingDiggerMouse {
public: SawbladeMouse() : TunnelingDiggerMouse("sawblade_mouse", "spr_sawblade_mouse", 500.0f, 0.34f, 24.0f) {}
};

class GliderMouse final : public GliderAirMouse {
public: GliderMouse() : GliderAirMouse("glider_mouse", "spr_glider_mouse", 150.0f, 10.0f, false, false) {}
};
class WasteFlyingMouse final : public GliderAirMouse {
public: WasteFlyingMouse() : GliderAirMouse("waste_flying_mouse", "spr_waste_flying_mouse", 300.0f, 290.0f, true, false) {}
};
class AirbroneExplosiveMouse final : public GliderAirMouse {
public: AirbroneExplosiveMouse() : GliderAirMouse("airbrone_explosive_mouse", "spr_airbrone_explosive_mouse", 500.0f, 490.0f, true, true) {}
};

class PenguinMouse final : public BombThrowerMouse {
public: PenguinMouse() : BombThrowerMouse("penguin_mouse", 170.0f, 0.60f, false, false) {}
};
class WaterPenguinMouse final : public BombThrowerMouse {
public: WaterPenguinMouse() : BombThrowerMouse("water_penguin_mouse", 100.0f, 0.72f, false, true) {}
};
class ArsonMouse final : public BombThrowerMouse {
public: ArsonMouse() : BombThrowerMouse("arson_mouse", 600.0f, 0.60f, true, false) {}
};

class FluteMouse final : public HealerBardMouse {
public: FluteMouse() : HealerBardMouse("flute_mouse", "spr_flute_mouse", "spr_flute_mouse_perform", 1200.0f, 200.0f) {}
};
class PriestMouse final : public HealerBardMouse {
public: PriestMouse() : HealerBardMouse("priest_mouse", "spr_priest_mouse", "spr_priest_mouse_perform", 1440.0f, 300.0f) {}
};
class PopeMouse final : public HealerBardMouse {
public: PopeMouse() : HealerBardMouse("pope_mouse", "spr_pope_mouse", "spr_pope_mouse_perform", 1960.0f, 600.0f) {}
};

class GiantMouse final : public GiantSmashMouse {
public: GiantMouse() : GiantSmashMouse("giant_mouse", "spr_giant_mouse", "spr_giant_mouse", "spr_giant_mouse", 1800.0f, false) {}
};
class PandaMouse final : public GiantSmashMouse {
public: PandaMouse() : GiantSmashMouse("panda_mouse", "spr_panda_mouse_has_small", "spr_panda_mouse_throw", "spr_panda_mouse", 1800.0f, true) {}
};
class WrestlerMouse final : public GiantSmashMouse {
public: WrestlerMouse() : GiantSmashMouse("wrestler_mouse", "spr_wrestler_mouse_has_small", "spr_wrestler_mouse_throw", "spr_wrestler_mouse", 3600.0f, true) {}
};

class WarriorMouse final : public CrossSummonerMouse {
public: WarriorMouse() : CrossSummonerMouse("warrior_mouse", "spr_warrior_mouse", "spr_warrior_mouse_summon", 720.0f, 20.0f) {}
};
class NarutoMouse final : public CrossSummonerMouse {
public: NarutoMouse() : CrossSummonerMouse("naruto_mouse", "spr_naruto_mouse", "spr_naruto_mouse_summon", 1680.0f, 50.0f) {}
};

// ============================================================================
// Refined BOSS helpers, 7 BOSS sub-entities, and 9 1:1 BOSS state machines
// ============================================================================

void BossDamagePlayerToTen(BattleWorld& world, CardBase* c) {
    if (c == nullptr || !c->alive || c->cardId != "player") {
        return;
    }
    if (c->hp > 10.0f) {
        c->OnDamaged(world, c->hp - 10.0f);
    }
}

// Unified cell-clear helper for refined BOSS skills. Always protects the
// indestructible "player" card, Floating (coffee) layer cards, invincible
// cards and already dead cards. Never calls AddCardLoss directly; combat
// deaths are counted once by BattleWorld::CleanupDeadEntities.
void BossDestroyCellCards(BattleWorld& world, int col, int row,
                          bool keepBase, bool keepCottonCandy, bool keepSodaBubble) {
    if (!world.IsInsideGrid(col, row)) {
        return;
    }
    GridCell* cell = world.GetCellMutable(col, row);
    if (cell == nullptr) {
        return;
    }
    for (int l = 0; l < 4; ++l) {
        const EntityId cid = cell->cardLayers[static_cast<size_t>(l)];
        if (cid == kInvalidEntityId) {
            continue;
        }
        CardBase* c = world.FindCard(cid);
        if (c == nullptr || !c->alive || c->hp <= 0.0f) {
            continue;
        }
        if (c->invincible || c->layer == CardLayer::Floating || c->cardId == "player") {
            continue;
        }
        if (keepBase && c->layer == CardLayer::Base) {
            continue;
        }
        if (keepCottonCandy && c->cardId == "cotton_candy") {
            continue;
        }
        if (keepSodaBubble && c->cardId == "soda_bubble") {
            continue;
        }
        c->OnDamaged(world, c->hp + 9999.0f);
        if (c->hp <= 0.0f) {
            c->alive = false;
        }
    }
}

// Cell crush variant used by ice_residue_ball: "player" is lowered to 10 HP
// instead of being exempted.
void BossCrushCellWithPlayerToTen(BattleWorld& world, int col, int row) {
    if (!world.IsInsideGrid(col, row)) {
        return;
    }
    GridCell* cell = world.GetCellMutable(col, row);
    if (cell == nullptr) {
        return;
    }
    for (int l = 0; l < 4; ++l) {
        const EntityId cid = cell->cardLayers[static_cast<size_t>(l)];
        if (cid == kInvalidEntityId) {
            continue;
        }
        CardBase* c = world.FindCard(cid);
        if (c == nullptr || !c->alive || c->hp <= 0.0f) {
            continue;
        }
        if (c->invincible || c->layer == CardLayer::Floating) {
            continue;
        }
        if (c->cardId == "player") {
            BossDamagePlayerToTen(world, c);
            continue;
        }
        c->OnDamaged(world, c->hp + 9999.0f);
        if (c->hp <= 0.0f) {
            c->alive = false;
        }
    }
}

bool CellHasAnyCard(BattleWorld& world, int col, int row) {
    if (!world.IsInsideGrid(col, row)) {
        return false;
    }
    const GridCell* cell = world.GetCell(col, row);
    if (cell == nullptr) {
        return false;
    }
    for (int l = 0; l < 4; ++l) {
        const EntityId cid = cell->cardLayers[static_cast<size_t>(l)];
        if (cid == kInvalidEntityId) {
            continue;
        }
        CardBase* c = world.FindCard(cid);
        if (c != nullptr && c->alive && c->hp > 0.0f) {
            return true;
        }
    }
    return false;
}

bool CellHasNonPlayerCard(BattleWorld& world, int col, int row) {
    if (!world.IsInsideGrid(col, row)) {
        return false;
    }
    const GridCell* cell = world.GetCell(col, row);
    if (cell == nullptr) {
        return false;
    }
    for (int l = 0; l < 4; ++l) {
        const EntityId cid = cell->cardLayers[static_cast<size_t>(l)];
        if (cid == kInvalidEntityId) {
            continue;
        }
        CardBase* c = world.FindCard(cid);
        if (c != nullptr && c->alive && c->hp > 0.0f && c->cardId != "player") {
            return true;
        }
    }
    return false;
}

int PickWaterRow(BattleWorld& world) {
    const int rows = std::max(1, world.GetRows());
    std::vector<int> candidates;
    for (int r = 0; r < rows; ++r) {
        if (IsRowWater(world, r)) {
            candidates.push_back(r);
        }
    }
    if (candidates.empty()) {
        return world.NextRandomInt(0, rows - 1);
    }
    return candidates[static_cast<size_t>(
        world.NextRandomInt(0, static_cast<int>(candidates.size()) - 1))];
}

std::vector< std::pair<int, int> > CollectCardCells(BattleWorld& world,
                                                    int minCol, int maxCol,
                                                    int minRow, int maxRow) {
    std::vector< std::pair<int, int> > out;
    const int cols = std::max(1, world.GetCols());
    const int rows = std::max(1, world.GetRows());
    const int c0 = ClampIndex(minCol, 0, cols - 1);
    const int c1 = ClampIndex(maxCol, c0, cols - 1);
    const int r0 = ClampIndex(minRow, 0, rows - 1);
    const int r1 = ClampIndex(maxRow, r0, rows - 1);
    for (int r = r0; r <= r1; ++r) {
        for (int c = c0; c <= c1; ++c) {
            if (CellHasAnyCard(world, c, r)) {
                out.emplace_back(c, r);
            }
        }
    }
    return out;
}

void SelectDistinctCells(BattleWorld& world, int count,
                         int minCol, int maxCol, int minRow, int maxRow,
                         std::vector< std::pair<int, int> >& out) {
    out.clear();
    const int cols = std::max(1, world.GetCols());
    const int rows = std::max(1, world.GetRows());
    const int c0 = ClampIndex(minCol, 0, cols - 1);
    const int c1 = ClampIndex(maxCol, c0, cols - 1);
    const int r0 = ClampIndex(minRow, 0, rows - 1);
    const int r1 = ClampIndex(maxRow, r0, rows - 1);
    for (int attempt = 0; attempt < 1000 && static_cast<int>(out.size()) < count; ++attempt) {
        const int c = world.NextRandomInt(c0, c1);
        const int r = world.NextRandomInt(r0, r1);
        bool dup = false;
        for (const auto& cell : out) {
            if (cell.first == c && cell.second == r) {
                dup = true;
                break;
            }
        }
        if (!dup) {
            out.emplace_back(c, r);
        }
    }
    for (int r = r0; r <= r1 && static_cast<int>(out.size()) < count; ++r) {
        for (int c = c0; c <= c1 && static_cast<int>(out.size()) < count; ++c) {
            bool dup = false;
            for (const auto& cell : out) {
                if (cell.first == c && cell.second == r) {
                    dup = true;
                    break;
                }
            }
            if (!dup) {
                out.emplace_back(c, r);
            }
        }
    }
}

// ---------------------------------------------------------------------------
// BOSS sub-entities (not present in enemies.json -> self-contained stats)
// ---------------------------------------------------------------------------

// 1/7: ice_residue_ball (1300 HP, ashProof=true, specialAsh=true)
class IceResidueBallEnemy final : public EnemyBase {
public:
    IceResidueBallEnemy() { ApplyDefaults(); }

    void OnCreate(BattleWorld& world) override {
        EnemyBase::OnCreate(world);
        ApplyDefaults();
        phase_ = 0;
        timer = 0;
    }

    void Configure(BattleWorld& world, float px, float py, int row, bool iceForm) {
        x = px;
        y = py;
        gridRow = row;
        const GridCoord gc = world.WorldToGrid(x, y);
        gridCol = gc.col;
        iceForm_ = iceForm;
        spriteName = iceForm ? "spr_ice_residue_ball" : "spr_fire_residue_ball";
        hp = 1300.0f;
        maxHp = 1300.0f;
        moveSpeed = 0.3f;
        atk = 0.0f;
        attackRange = 0.0f;
        ashProof = true;
        specialAsh = true;
        feature = TargetFeature::Land;
        phase_ = 0;
        timer = 0;
        drawAlpha = 1.0f;
    }

    void OnStep(BattleWorld& world) override {
        if (!alive || world.IsPaused()) {
            return;
        }
        if (flashValue > 0.0f) {
            flashValue = std::max(0.0f, flashValue - 10.0f);
        }
        if (hp <= 0.0f) {
            alive = false;
            state = EnemyState::Dead;
            return;
        }
        ++timer;
        if (phase_ == 0) {
            if (timer >= 39) {
                timer = 0;
                phase_ = 1;
                spriteName = iceForm_ ? "spr_ice_residue_ball" : "spr_fire_residue_ball";
            }
        } else if (phase_ == 1) {
            x -= 0.3f;
        }
        const GridCoord gc = world.WorldToGrid(x, y);
        gridCol = gc.col;
        gridRow = gc.row;
        if (phase_ == 1 && gridRow >= 0 && gridCol >= 0) {
            BossCrushCellWithPlayerToTen(world, gridCol, gridRow);
        }
    }

private:
    void ApplyDefaults() {
        hp = 1300.0f;
        maxHp = 1300.0f;
        moveSpeed = 0.3f;
        atk = 0.0f;
        atkCycle = 36;
        attackRange = 0.0f;
        ashProof = true;
        specialAsh = true;
        feature = TargetFeature::Land;
        spriteName = "spr_ice_residue_ball";
        canUseLadder = false;
        giantType = false;
        isBoss = false;
        iceForm_ = true;
        phase_ = 0;
        timer = 0;
    }

    bool iceForm_ = true;
    int phase_ = 0;
};

// 2/7: pharaoh_scarab (500 HP, moveSpeed=1.8, specialAsh=true, atk=2000)
class PharaohScarabEnemy final : public EnemyBase {
public:
    PharaohScarabEnemy() { ApplyDefaults(); }

    void OnCreate(BattleWorld& world) override {
        EnemyBase::OnCreate(world);
        ApplyDefaults();
    }

    void Configure(BattleWorld& world, float px, float py, int col, int row) {
        x = px;
        y = py;
        gridCol = col;
        gridRow = row;
        hp = 500.0f;
        maxHp = 500.0f;
        moveSpeed = 1.8f;
        atk = 2000.0f;
        atkCycle = 36;
        attackRange = 90.0f;
        specialAsh = true;
        feature = TargetFeature::Land;
        spriteName = "spr_scarab";
        state = EnemyState::Normal;
        timer = 0;
        attackTimer = 0;
        targetCardId = kInvalidEntityId;
        acting_ = false;
        actTimer_ = 0;
        damageDone_ = false;
        drawAlpha = 1.0f;
        const GridCoord gc = world.WorldToGrid(x, y);
        gridCol = gc.col;
        gridRow = gc.row;
    }

    void OnStep(BattleWorld& world) override {
        if (!alive || world.IsPaused()) {
            return;
        }
        // obj_pharaoh_scarab/Step_2.gml clears all crowd-control ailments.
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
        if (hp <= 0.0f) {
            alive = false;
            state = EnemyState::Dead;
            return;
        }
        const GridCoord gc = world.WorldToGrid(x, y);
        gridCol = gc.col;
        gridRow = gc.row;
        if (acting_) {
            ++actTimer_;
            if (!damageDone_) {
                damageDone_ = true;
                if (CardBase* target = world.FindCard(attackTarget_)) {
                    if (target->alive && target->hp > 0.0f) {
                        if (target->cardId == "player") {
                            BossDamagePlayerToTen(world, target);
                        } else if (!target->invincible) {
                            target->OnDamaged(world, 2000.0f);
                            if (target->hp <= 0.0f) {
                                target->alive = false;
                            }
                        }
                    }
                }
            }
            if (actTimer_ >= 24) {
                hp = 0.0f;
                alive = false;
                state = EnemyState::Dead;
            }
            return;
        }
        ++timer;
        x -= moveSpeed;
        CardBase* best = nullptr;
        for (const auto& up : world.GetCards()) {
            CardBase* c = up.get();
            if (c == nullptr || !c->alive || c->hp <= 0.0f) {
                continue;
            }
            if (c->gridRow != gridRow || c->layer == CardLayer::Floating) {
                continue;
            }
            const float dx = x - c->x;
            if (dx > 0.0f && dx <= attackRange) {
                if (best == nullptr || c->x > best->x) {
                    best = c;
                }
            }
        }
        if (best != nullptr) {
            acting_ = true;
            actTimer_ = 0;
            attackTarget_ = best->id;
            damageDone_ = false;
            state = EnemyState::Attack;
        }
    }

private:
    void ApplyDefaults() {
        hp = 500.0f;
        maxHp = 500.0f;
        moveSpeed = 1.8f;
        atk = 2000.0f;
        atkCycle = 36;
        attackRange = 90.0f;
        ashProof = false;
        specialAsh = true;
        feature = TargetFeature::Land;
        spriteName = "spr_scarab";
        canUseLadder = false;
        giantType = false;
        isBoss = false;
        acting_ = false;
        actTimer_ = 0;
        attackTarget_ = kInvalidEntityId;
        damageDone_ = false;
    }

    bool acting_ = false;
    int actTimer_ = 0;
    EntityId attackTarget_ = kInvalidEntityId;
    bool damageDone_ = false;
};

// 3/7: pete_claw (900 HP * scale, specialAsh=true, 180f dwell crush)
class PeteClawEnemy final : public EnemyBase {
public:
    PeteClawEnemy() { ApplyDefaults(); }

    void OnCreate(BattleWorld& world) override {
        EnemyBase::OnCreate(world);
        ApplyDefaults();
    }

    void Configure(BattleWorld& world, float px, float py, int col, int row, float hpValue) {
        x = px;
        y = py;
        gridCol = col;
        gridRow = row;
        hp = hpValue;
        maxHp = hpValue;
        moveSpeed = 0.0f;
        atk = 0.0f;
        attackRange = 0.0f;
        specialAsh = true;
        feature = TargetFeature::Land;
        spriteName = "spr_pete_claw";
        timer = 0;
        drawAlpha = 1.0f;
        const GridCoord gc = world.WorldToGrid(x, y);
        if (gc.col >= 0 || gc.row >= 0) {
            gridCol = col;
            gridRow = row;
        }
    }

    void OnStep(BattleWorld& world) override {
        if (!alive || world.IsPaused()) {
            return;
        }
        if (flashValue > 0.0f) {
            flashValue = std::max(0.0f, flashValue - 10.0f);
        }
        if (hp <= 0.0f) {
            alive = false;
            state = EnemyState::Dead;
            return;
        }
        ++timer;
        const GridCoord gc = world.WorldToGrid(x, y);
        if (world.IsInsideGrid(gc.col, gc.row)) {
            gridCol = gc.col;
            gridRow = gc.row;
        }
        if (timer >= 180) {
            BossDestroyCellCards(world, gridCol, gridRow, true, true, false);
            BattleEventBus::Instance().EmitVfx("spr_pete_claw_effect", x, y, 1.5f, 24);
            hp = 0.0f;
            alive = false;
            state = EnemyState::Dead;
        }
    }

private:
    void ApplyDefaults() {
        hp = 900.0f;
        maxHp = 900.0f;
        moveSpeed = 0.0f;
        atk = 0.0f;
        atkCycle = 36;
        attackRange = 0.0f;
        ashProof = false;
        specialAsh = true;
        feature = TargetFeature::Land;
        spriteName = "spr_pete_claw";
        canUseLadder = false;
        giantType = false;
        isBoss = false;
        timer = 0;
        drawAlpha = 1.0f;
    }
};

// 4/7: pete_spike (2500 HP * scale, specialAsh=true, vanish after 560f)
class PeteSpikeEnemy final : public EnemyBase {
public:
    PeteSpikeEnemy() { ApplyDefaults(); }

    void OnCreate(BattleWorld& world) override {
        EnemyBase::OnCreate(world);
        ApplyDefaults();
    }

    void Configure(BattleWorld& world, float px, float py, int row, float hpValue) {
        x = px;
        y = py;
        hp = hpValue;
        maxHp = hpValue;
        gridRow = row;
        const GridCoord gc = world.WorldToGrid(x, y);
        gridCol = gc.col;
        moveSpeed = 0.0f;
        atk = 0.0f;
        attackRange = 0.0f;
        specialAsh = true;
        feature = TargetFeature::Land;
        spriteName = "spr_pete_spike";
        timer = 0;
        drawAlpha = 1.0f;
    }

    void OnStep(BattleWorld& world) override {
        if (!alive || world.IsPaused()) {
            return;
        }
        if (flashValue > 0.0f) {
            flashValue = std::max(0.0f, flashValue - 10.0f);
        }
        if (hp <= 0.0f) {
            alive = false;
            state = EnemyState::Dead;
            return;
        }
        ++timer;
        const GridCoord gc = world.WorldToGrid(x, y);
        if (world.IsInsideGrid(gc.col, gc.row)) {
            gridCol = gc.col;
            gridRow = gc.row;
        }
        if (timer >= 560) {
            hp = 0.0f;
            alive = false;
            state = EnemyState::Dead;
        }
    }

private:
    void ApplyDefaults() {
        hp = 2500.0f;
        maxHp = 2500.0f;
        moveSpeed = 0.0f;
        atk = 0.0f;
        atkCycle = 36;
        attackRange = 0.0f;
        ashProof = false;
        specialAsh = true;
        feature = TargetFeature::Land;
        spriteName = "spr_pete_spike";
        canUseLadder = false;
        giantType = false;
        isBoss = false;
        timer = 0;
        drawAlpha = 1.0f;
    }
};

// 5/7: messenger_mace (5000 HP * scale, ashProof=true, specialAsh=true, flame siphon)
class MessengerMaceEnemy final : public EnemyBase {
public:
    MessengerMaceEnemy() { ApplyDefaults(); }

    void OnCreate(BattleWorld& world) override {
        EnemyBase::OnCreate(world);
        ApplyDefaults();
    }

    void Configure(BattleWorld& world, float px, float py, float xSpeed, float ySpeed,
                   float hpValue) {
        x = px;
        y = py;
        xSpeed_ = xSpeed;
        ySpeed_ = ySpeed;
        hp = hpValue;
        maxHp = hpValue;
        moveSpeed = 0.0f;
        atk = 0.0f;
        attackRange = 0.0f;
        ashProof = true;
        specialAsh = true;
        feature = TargetFeature::Land;
        spriteName = "spr_messenger_mace";
        phase_ = 0;
        timer = 0;
        drawAlpha = 1.0f;
        const GridCoord gc = world.WorldToGrid(x, y);
        gridCol = gc.col;
        gridRow = gc.row;
    }

    void OnStep(BattleWorld& world) override {
        if (!alive || world.IsPaused()) {
            return;
        }
        if (flashValue > 0.0f) {
            flashValue = std::max(0.0f, flashValue - 10.0f);
        }
        if (hp <= 0.0f) {
            alive = false;
            state = EnemyState::Dead;
            return;
        }
        ++timer;
        if (phase_ == 0) {
            x += xSpeed_;
            y += ySpeed_;
            if (timer >= 120) {
                timer = 0;
                phase_ = 1;
            }
        } else if (phase_ == 1) {
            if (timer >= 54) {
                timer = 0;
                phase_ = 2;
            }
        } else {
            const int stolen = world.CollectFlamesNear(x + 20.0f, y - 250.0f, 120.0f);
            if (stolen > 0) {
                world.AddFlame(-stolen);
            }
        }
        const GridCoord gc = world.WorldToGrid(x, y);
        if (world.IsInsideGrid(gc.col, gc.row)) {
            gridCol = gc.col;
            gridRow = gc.row;
        }
    }

private:
    void ApplyDefaults() {
        hp = 5000.0f;
        maxHp = 5000.0f;
        moveSpeed = 0.0f;
        atk = 0.0f;
        atkCycle = 36;
        attackRange = 0.0f;
        ashProof = true;
        specialAsh = true;
        feature = TargetFeature::Land;
        spriteName = "spr_messenger_mace";
        canUseLadder = false;
        giantType = false;
        isBoss = false;
        xSpeed_ = 0.0f;
        ySpeed_ = 0.0f;
        phase_ = 0;
        timer = 0;
        drawAlpha = 1.0f;
    }

    float xSpeed_ = 0.0f;
    float ySpeed_ = 0.0f;
    int phase_ = 0;
};

// 6/7: messenger_poop (900 HP, specialAsh=true, cross fog + cross crush)
class MessengerPoopEnemy final : public EnemyBase {
public:
    MessengerPoopEnemy() { ApplyDefaults(); }

    void OnCreate(BattleWorld& world) override {
        EnemyBase::OnCreate(world);
        ApplyDefaults();
    }

    void Configure(BattleWorld& world, float px, float py) {
        x = px;
        y = py;
        hp = 900.0f;
        maxHp = 900.0f;
        moveSpeed = 0.0f;
        atk = 0.0f;
        attackRange = 0.0f;
        specialAsh = true;
        feature = TargetFeature::Land;
        spriteName = "spr_messenger_poop";
        phase_ = 0;
        timer = 0;
        drawAlpha = 1.0f;
        const GridCoord gc = world.WorldToGrid(x, y);
        gridCol = gc.col;
        gridRow = gc.row;
    }

    void OnStep(BattleWorld& world) override {
        if (!alive || world.IsPaused()) {
            return;
        }
        if (flashValue > 0.0f) {
            flashValue = std::max(0.0f, flashValue - 10.0f);
        }
        if (hp <= 0.0f) {
            alive = false;
            state = EnemyState::Dead;
            return;
        }
        ++timer;
        const GridCoord gc = world.WorldToGrid(x, y);
        gridCol = gc.col;
        gridRow = gc.row;
        if (phase_ == 0) {
            if (timer >= 29) {
                timer = 0;
                phase_ = 1;
            }
        } else if (phase_ == 1) {
            if (timer == 45) {
                BattleEventBus::Instance().EmitVfx("spr_messenger_fog", x, y - 60.0f, 1.6f, 24);
                BattleEventBus::Instance().EmitVfx("spr_messenger_fog", x - kGridCellSizeX, y - 60.0f, 1.6f, 24);
                BattleEventBus::Instance().EmitVfx("spr_messenger_fog", x + kGridCellSizeX, y - 60.0f, 1.6f, 24);
                BattleEventBus::Instance().EmitVfx("spr_messenger_fog", x, y - 60.0f - kGridCellSizeY, 1.6f, 24);
                BattleEventBus::Instance().EmitVfx("spr_messenger_fog", x, y - 60.0f + kGridCellSizeY, 1.6f, 24);
            }
            if (timer >= 180) {
                for (int dc = -1; dc <= 1; ++dc) {
                    for (int dr = -1; dr <= 1; ++dr) {
                        if (std::abs(dc) + std::abs(dr) > 1) {
                            continue;
                        }
                        BossDestroyCellCards(world, gridCol + dc, gridRow + dr, false, false, false);
                    }
                }
                hp = 0.0f;
                alive = false;
                state = EnemyState::Dead;
            }
        }
    }

private:
    void ApplyDefaults() {
        hp = 900.0f;
        maxHp = 900.0f;
        moveSpeed = 0.0f;
        atk = 0.0f;
        atkCycle = 36;
        attackRange = 0.0f;
        ashProof = false;
        specialAsh = true;
        feature = TargetFeature::Land;
        spriteName = "spr_messenger_poop";
        canUseLadder = false;
        giantType = false;
        isBoss = false;
        phase_ = 0;
        timer = 0;
        drawAlpha = 1.0f;
    }

    int phase_ = 0;
};

// 7/7: baron_bats (900 HP, specialAsh=true, fly 120f, hover 180f then crush)
class BaronBatsEnemy final : public EnemyBase {
public:
    BaronBatsEnemy() { ApplyDefaults(); }

    void OnCreate(BattleWorld& world) override {
        EnemyBase::OnCreate(world);
        ApplyDefaults();
    }

    void Configure(BattleWorld& world, float px, float py, float xSpeed, float ySpeed,
                   int fallbackRow) {
        x = px;
        y = py;
        xSpeed_ = xSpeed;
        ySpeed_ = ySpeed;
        hp = 900.0f;
        maxHp = 900.0f;
        moveSpeed = 0.0f;
        atk = 0.0f;
        attackRange = 0.0f;
        specialAsh = true;
        feature = TargetFeature::Land;
        spriteName = "spr_baron_bats";
        phase_ = 0;
        timer = 0;
        drawAlpha = 0.0f;
        drawScaleX = 0.9f;
        const GridCoord gc = world.WorldToGrid(x, y);
        gridCol = gc.col;
        gridRow = (gc.row >= 0 && gc.row < world.GetRows()) ? gc.row : fallbackRow;
    }

    void OnStep(BattleWorld& world) override {
        if (!alive || world.IsPaused()) {
            return;
        }
        if (flashValue > 0.0f) {
            flashValue = std::max(0.0f, flashValue - 10.0f);
        }
        if (hp <= 0.0f) {
            alive = false;
            state = EnemyState::Dead;
            return;
        }
        ++timer;
        if (phase_ == 0) {
            drawAlpha = std::min(1.0f, drawAlpha + 0.1f);
            drawScaleX = std::min(1.8f, drawScaleX + 0.09f);
            if (timer >= 10) {
                drawAlpha = 1.0f;
                drawScaleX = 1.8f;
                timer = 0;
                phase_ = 1;
            }
        } else if (phase_ == 1) {
            x += xSpeed_;
            y += ySpeed_;
            if (timer >= 120) {
                timer = 0;
                phase_ = 2;
            }
        } else {
            if (timer >= 180) {
                BossDestroyCellCards(world, gridCol, gridRow, false, false, false);
                hp = 0.0f;
                alive = false;
                state = EnemyState::Dead;
            }
        }
        const GridCoord gc = world.WorldToGrid(x, y);
        if (world.IsInsideGrid(gc.col, gc.row)) {
            gridCol = gc.col;
            gridRow = gc.row;
        }
    }

private:
    void ApplyDefaults() {
        hp = 900.0f;
        maxHp = 900.0f;
        moveSpeed = 0.0f;
        atk = 0.0f;
        atkCycle = 36;
        attackRange = 0.0f;
        ashProof = false;
        specialAsh = true;
        feature = TargetFeature::Land;
        spriteName = "spr_baron_bats";
        canUseLadder = false;
        giantType = false;
        isBoss = false;
        xSpeed_ = 0.0f;
        ySpeed_ = 0.0f;
        phase_ = 0;
        timer = 0;
        drawAlpha = 0.0f;
        drawScaleX = 0.9f;
    }

    float xSpeed_ = 0.0f;
    float ySpeed_ = 0.0f;
    int phase_ = 0;
};

// ---------------------------------------------------------------------------
// Refined BOSS base (control immunity, exact state timers, no slowdown padding)
// ---------------------------------------------------------------------------
class RefinedBossBase : public EnemyBase {
public:
    RefinedBossBase(const char* idStr, float bossHp, TargetFeature feat)
        : defaultId_(idStr), baseBossHp_(bossHp) {
        enemyId = defaultId_;
        hp = baseBossHp_;
        maxHp = baseBossHp_;
        isBoss = true;
        ashProof = true;
        giantType = true;
        moveSpeed = 0.0f;
        atk = 0.0f;
        attackRange = 0.0f;
        canUseLadder = false;
        feature = feat;
    }

    void OnCreate(BattleWorld& world) override {
        EnemyBase::OnCreate(world);
        enemyId = defaultId_;
        isBoss = true;
        ashProof = true;
        giantType = true;
        moveSpeed = 0.0f;
        atk = 0.0f;
        attackRange = 0.0f;
        canUseLadder = false;
        if (hp < baseBossHp_ * 0.5f) {
            hp = baseBossHp_;
            maxHp = baseBossHp_;
        }
        if (maxHp < hp) {
            maxHp = hp;
        }
        frozenTimer = 0;
        isFrozen = false;
        stunTimer = 0;
        isStun = false;
        scareTimer = 0;
        isScare = false;
        iceTimer = 0;
        isSlowdown = false;
        drawAlpha = 1.0f;
        drawScaleX = 1.0f;
        timer = 0;
        bossState = BossState::Appear;
        observedState_ = BossState::Appear;
        OnBossCreate(world);
    }

    void OnStep(BattleWorld& world) override {
        if (!alive || world.IsPaused()) {
            return;
        }
        // All 9 refined BOSSes are immune to control ailments every frame.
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

        UpdateOngoing(world);

        if (hp <= 0.0f) {
            if (bossState != BossState::Death) {
                ChangeState(world, BossState::Death);
                OnBossDeathStart(world);
            }
            ++timer;
            return;
        }

        if (bossState != observedState_) {
            observedState_ = bossState;
            timer = 0;
            OnEnterState(world, bossState);
        }

        OnStepBoss(world);
        ++timer;

        const GridCoord gc = world.WorldToGrid(x, y);
        gridCol = gc.col;
        gridRow = gc.row;
    }

    void OnDie(BattleWorld& world) override {
        (void)world;
        BattleEventBus::Instance().EmitSfx("snd_coke_bomb_explode", 0.95f);
        BattleEventBus::Instance().EmitVfx("spr_coke_bomb_explode", x, y, 2.4f, 34);
    }

protected:
    virtual void OnBossCreate(BattleWorld& world) = 0;
    virtual void OnEnterState(BattleWorld& world, BossState s) = 0;
    virtual void OnStepBoss(BattleWorld& world) = 0;
    virtual void UpdateOngoing(BattleWorld& /*world*/) {}
    virtual void OnBossDeathStart(BattleWorld& /*world*/) {}

    void ChangeState(BattleWorld& world, BossState s) {
        bossState = s;
        observedState_ = s;
        timer = 0;
        OnEnterState(world, s);
    }

    std::string defaultId_;
    float baseBossHp_ = 10000.0f;
    BossState observedState_ = BossState::Appear;
};

// ============================================================================
// 1. BOSS: ice_residue (冰渣, 12,000 HP — Ice / Fire mortar & rolling ball)
// ============================================================================
class IceResidueBoss final : public RefinedBossBase {
public:
    IceResidueBoss() : RefinedBossBase("ice_residue", 12000.0f, TargetFeature::Land) {}

protected:
    void OnBossCreate(BattleWorld& world) override {
        iceForm_ = true;
        skillCount_ = 0;
        bullets_.clear();
        const int rows = std::max(1, world.GetRows());
        gridRow = ClampIndex(gridRow, 0, rows - 1);
        const WorldPos p = world.GridToWorld(10, gridRow);
        x = p.x - 80.0f;
        y = p.y + 30.0f;
        const GridCoord gc = world.WorldToGrid(x, y);
        gridCol = gc.col;
        gridRow = ClampIndex(gc.row, 0, rows - 1);
        bossState = BossState::Appear;
        observedState_ = BossState::Appear;
        timer = 0;
        drawAlpha = 1.0f;
        spriteName = AppearSprite();
    }

    void OnEnterState(BattleWorld& world, BossState s) override {
        (void)world;
        switch (s) {
            case BossState::Appear: spriteName = AppearSprite(); drawAlpha = 1.0f; break;
            case BossState::Idle: spriteName = ReadySprite(); break;
            case BossState::Skill1: break;
            case BossState::Skill2: break;
            case BossState::Disappear: spriteName = DisappearSprite(); break;
            case BossState::Death: spriteName = iceForm_ ? "spr_ice_residue_death" : "spr_fire_residue_death"; break;
            default: break;
        }
    }

    void UpdateOngoing(BattleWorld& world) override {
        for (size_t i = 0; i < bullets_.size();) {
            IceBullet& b = bullets_[i];
            b.x += b.moveSpeed;
            b.y -= b.cvspeed;
            b.cvspeed -= b.cgravity;
            bool remove = false;
            if (b.x > 2200.0f || b.y > 1200.0f || b.x < -200.0f || b.y < -200.0f) {
                remove = true;
            }
            const WorldPos target = world.GridToWorld(b.col, b.row);
            if (b.x >= target.x - 10.0f && b.x <= target.x + 10.0f) {
                HitIceBulletCell(world, b.col, b.row);
                BattleEventBus::Instance().EmitVfx("spr_ice_residue_bullet_effect",
                                                   b.x, b.y, 1.5f, 24);
                remove = true;
            }
            if (remove) {
                bullets_.erase(bullets_.begin() + static_cast<long>(i));
            } else {
                ++i;
            }
        }
    }

    void OnStepBoss(BattleWorld& world) override {
        const int t = timer;
        switch (bossState) {
            case BossState::Appear:
                drawAlpha = 1.0f;
                spriteName = AppearSprite();
                if (t >= 44) {
                    ChangeState(world, BossState::Idle);
                }
                break;
            case BossState::Idle:
                spriteName = ReadySprite();
                if (skillCount_ == 0) {
                    ChangeState(world, BossState::Skill1);
                    skillCount_ = 1;
                } else {
                    ChangeState(world, BossState::Skill2);
                    skillCount_ = 0;
                }
                break;
            case BossState::Skill1:
                spriteName = (t <= 239) ? ReadySprite() : Skill1Sprite();
                if (t == 270) {
                    SpawnBall(world);
                }
                if (t >= 319) {
                    ChangeState(world, BossState::Disappear);
                }
                break;
            case BossState::Skill2:
                spriteName = Skill2Sprite();
                if (t % 85 == 45) {
                    FireBullet(world);
                }
                if (t >= 425) {
                    ChangeState(world, BossState::Disappear);
                }
                break;
            case BossState::Disappear:
                spriteName = DisappearSprite();
                if (t == 44) {
                    drawAlpha = 0.0f;
                }
                if (t >= 210) {
                    const int rows = std::max(1, world.GetRows());
                    const int newRow = world.NextRandomInt(0, rows - 1);
                    const WorldPos p = world.GridToWorld(10, newRow);
                    x = p.x - 80.0f;
                    y = p.y + 30.0f;
                    gridRow = newRow;
                    gridCol = world.WorldToGrid(x, y).col;
                    drawAlpha = 1.0f;
                    iceForm_ = (world.NextRandomInt(1, 100) <= 50);
                    ChangeState(world, BossState::Appear);
                }
                break;
            case BossState::Death:
                spriteName = iceForm_ ? "spr_ice_residue_death" : "spr_fire_residue_death";
                break;
            default:
                break;
        }
    }

private:
    struct IceBullet {
        int col = 0;
        int row = 0;
        float x = 0.0f;
        float y = 0.0f;
        float moveSpeed = 0.0f;
        float cvspeed = 0.0f;
        float cgravity = 0.2f;
    };

    std::string AppearSprite() const {
        return iceForm_ ? "spr_ice_residue_appear" : "spr_fire_residue_appear";
    }
    std::string ReadySprite() const {
        return iceForm_ ? "spr_ice_residue_skill_1_ready" : "spr_fire_residue_skill_1_ready";
    }
    std::string Skill1Sprite() const {
        return iceForm_ ? "spr_ice_residue_skill_1" : "spr_fire_residue_skill_1";
    }
    std::string Skill2Sprite() const {
        return iceForm_ ? "spr_ice_residue_skill_2" : "spr_fire_residue_skill_2";
    }
    std::string DisappearSprite() const {
        return iceForm_ ? "spr_ice_residue_disappear" : "spr_fire_residue_disappear";
    }

    void SpawnBall(BattleWorld& world) {
        const float bx = x - 80.0f;
        const float by = y - 5.0f;
        const EntityId eid = world.SpawnEnemy("ice_residue_ball", gridRow, bx, 1.0f);
        if (EnemyBase* e = world.FindEnemy(eid)) {
            if (e->enemyId == "ice_residue_ball") {
                static_cast<IceResidueBallEnemy*>(e)->Configure(world, bx, by, gridRow, iceForm_);
            }
        }
    }

    int FindLeftmostNonPlayerCol(BattleWorld& world, int row) const {
        const int cols = std::max(1, world.GetCols());
        for (int c = 0; c < cols; ++c) {
            if (CellHasNonPlayerCard(world, c, row)) {
                return c;
            }
        }
        return 0;
    }

    void FireBullet(BattleWorld& world) {
        const int targetCol = FindLeftmostNonPlayerCol(world, gridRow);
        IceBullet b;
        b.col = targetCol;
        b.row = gridRow;
        b.x = x - 60.0f;
        b.y = y - 180.0f;
        const float targetX = world.GridToWorld(targetCol, gridRow).x;
        const float distanceX = targetX - b.x;
        float flight = 75.0f + (distanceX / 1000.0f) * 45.0f;
        if (flight < 75.0f) flight = 75.0f;
        if (flight > 120.0f) flight = 120.0f;
        const float totalDistanceY = 600.0f;
        b.cgravity = (2.0f * totalDistanceY) / (flight * flight);
        b.moveSpeed = distanceX / flight;
        b.cvspeed = (totalDistanceY - 0.05f * b.cgravity * flight * flight) / flight;
        bullets_.push_back(b);
    }

    void HitIceBulletCell(BattleWorld& world, int col, int row) {
        if (!world.IsInsideGrid(col, row)) {
            return;
        }
        GridCell* cell = world.GetCellMutable(col, row);
        if (cell == nullptr) {
            return;
        }
        const int order[4] = {
            static_cast<int>(CardLayer::Overlay),
            static_cast<int>(CardLayer::Main),
            static_cast<int>(CardLayer::Base),
            static_cast<int>(CardLayer::Floating),
        };
        for (int idx = 0; idx < 4; ++idx) {
            const EntityId cid = cell->cardLayers[static_cast<size_t>(order[idx])];
            if (cid == kInvalidEntityId) {
                continue;
            }
            CardBase* c = world.FindCard(cid);
            if (c == nullptr || !c->alive || c->hp <= 0.0f || c->cardId == "player") {
                continue;
            }
            c->OnDamaged(world, 2000.0f);
            if (c->hp <= 0.0f) {
                c->alive = false;
            }
            break;
        }
    }

    bool iceForm_ = true;
    int skillCount_ = 0;
    std::vector<IceBullet> bullets_;
};

// ============================================================================
// 2. BOSS: rumble (轰隆隆, 20,000 HP — 2x2 stomp, drop missiles, row laser)
// ============================================================================
class RumbleBoss final : public RefinedBossBase {
public:
    RumbleBoss() : RefinedBossBase("rumble", 20000.0f, TargetFeature::Land) {}

protected:
    void OnBossCreate(BattleWorld& world) override {
        jumpTimes_ = 0;
        waitTime_ = 0;
        xMoveSpeed_ = 0.0f;
        yMoveSpeed_ = 0.0f;
        targetCol_ = -1;
        targetRow_ = -1;
        available_.clear();
        missiles_.clear();
        feature = TargetFeature::Land;
        const int rows = std::max(1, world.GetRows());
        gridRow = ClampIndex(gridRow, 0, rows - 1);
        const WorldPos p = world.GridToWorld(10, gridRow);
        x = p.x - 80.0f;
        y = p.y + 30.0f;
        const GridCoord gc = world.WorldToGrid(x, y);
        gridCol = gc.col;
        gridRow = ClampIndex(gc.row, 0, rows - 1);
        bossState = BossState::Appear;
        observedState_ = BossState::Appear;
        timer = 0;
        drawAlpha = 1.0f;
        spriteName = "spr_rumble_appear";
    }

    void OnEnterState(BattleWorld& world, BossState s) override {
        (void)world;
        switch (s) {
            case BossState::Appear: feature = TargetFeature::Land; spriteName = "spr_rumble_appear"; break;
            case BossState::Idle: feature = TargetFeature::Land; spriteName = "spr_rumble_idle"; break;
            case BossState::Launch: feature = TargetFeature::Air; spriteName = "spr_rumble_launch"; break;
            case BossState::Move: feature = TargetFeature::Air; break;
            case BossState::Drop: feature = TargetFeature::Air; spriteName = "spr_rumble_drop"; break;
            case BossState::Skill1: feature = TargetFeature::Land; spriteName = "spr_rumble_skill_1"; available_.clear(); break;
            case BossState::Skill2: feature = TargetFeature::Land; spriteName = "spr_rumble_skill_2"; break;
            case BossState::Skill3: feature = TargetFeature::Land; spriteName = "spr_rumble_skill_3"; break;
            case BossState::Death: feature = TargetFeature::Land; spriteName = "spr_rumble_death"; break;
            default: break;
        }
    }

    void UpdateOngoing(BattleWorld& world) override {
        for (size_t i = 0; i < missiles_.size();) {
            RumbleMissile& m = missiles_[i];
            ++m.timer;
            bool remove = false;
            if (m.state == 0) {
                m.y -= 15.0f;
                if (m.y <= -200.0f) {
                    const WorldPos tp = world.GridToWorld(m.targetCol, m.targetRow);
                    m.x = tp.x;
                    m.y = tp.y - 1080.0f;
                    m.state = 1;
                }
            }
            if (m.state == 1) {
                const WorldPos tp = world.GridToWorld(m.targetCol, m.targetRow);
                m.y += 15.0f;
                if (m.y >= tp.y) {
                    BossDestroyCellCards(world, m.targetCol, m.targetRow, false, false, false);
                    BattleEventBus::Instance().EmitVfx("spr_arno_bullet_effect", m.x, m.y, 1.5f, 24);
                    remove = true;
                }
            }
            if (remove) {
                missiles_.erase(missiles_.begin() + static_cast<long>(i));
            } else {
                ++i;
            }
        }
    }

    void OnStepBoss(BattleWorld& world) override {
        const int t = timer;
        switch (bossState) {
            case BossState::Appear:
                spriteName = "spr_rumble_appear";
                if (t >= 54) {
                    ChangeState(world, BossState::Idle);
                }
                break;
            case BossState::Idle:
                spriteName = "spr_rumble_idle";
                if (t >= waitTime_) {
                    waitTime_ = 300;
                    ChangeState(world, BossState::Launch);
                }
                break;
            case BossState::Launch:
                spriteName = "spr_rumble_launch";
                if (t == 134) {
                    const int rows = std::max(1, world.GetRows());
                    const int cols = std::max(1, world.GetCols());
                    const int rowLo = std::min(1, rows - 1);
                    targetRow_ = world.NextRandomInt(rowLo, rows - 1);
                    if (jumpTimes_ == 0 || jumpTimes_ == 2) {
                        const int colLo = ClampIndex(3, 0, cols - 1);
                        const int colHi = ClampIndex(6, colLo, cols - 1);
                        targetCol_ = world.NextRandomInt(colLo, colHi);
                        const WorldPos land = world.GridToWorld(targetCol_, targetRow_);
                        xMoveSpeed_ = (land.x - 10.0f - x) / 180.0f;
                        yMoveSpeed_ = (land.y + 33.0f - y) / 180.0f;
                    } else {
                        targetCol_ = 10;
                        const WorldPos land = world.GridToWorld(10, targetRow_);
                        xMoveSpeed_ = (land.x - 80.0f - x) / 180.0f;
                        yMoveSpeed_ = (land.y + 33.0f - y) / 180.0f;
                    }
                    ChangeState(world, BossState::Move);
                }
                break;
            case BossState::Move:
                feature = TargetFeature::Air;
                spriteName = (xMoveSpeed_ <= 0.0f) ? "spr_rumble_move_forward"
                                                   : "spr_rumble_move_backword";
                x += xMoveSpeed_;
                y += yMoveSpeed_;
                if (t >= 180) {
                    if (jumpTimes_ == 0 || jumpTimes_ == 2) {
                        ChangeState(world, BossState::Skill3);
                    } else {
                        ChangeState(world, BossState::Drop);
                    }
                }
                break;
            case BossState::Drop:
                spriteName = "spr_rumble_drop";
                if (t >= 104) {
                    if (jumpTimes_ == 1) {
                        ChangeState(world, BossState::Skill1);
                    } else {
                        ChangeState(world, BossState::Skill2);
                    }
                }
                break;
            case BossState::Skill1:
                spriteName = "spr_rumble_skill_1";
                if (t == 19) {
                    available_ = CollectCardCells(world, 0, world.GetCols() - 2,
                                                  0, world.GetRows() - 2);
                }
                if (t == 20 && !available_.empty()) {
                    const int pick = world.NextRandomInt(0, static_cast<int>(available_.size()) - 1);
                    const std::pair<int, int> cell = available_[static_cast<size_t>(pick)];
                    available_.erase(available_.begin() + pick);
                    RumbleMissile m;
                    m.targetCol = cell.first;
                    m.targetRow = cell.second;
                    m.x = x - 60.0f;
                    m.y = y - 180.0f;
                    m.state = 0;
                    m.timer = 0;
                    missiles_.push_back(m);
                }
                if (t >= 79) {
                    ++jumpTimes_;
                    ChangeState(world, BossState::Idle);
                }
                break;
            case BossState::Skill2:
                spriteName = "spr_rumble_skill_2";
                if (t == 480) {
                    const int cols = std::max(1, world.GetCols());
                    for (int c = 0; c < cols; ++c) {
                        BossDestroyCellCards(world, c, gridRow, true, false, false);
                    }
                    BattleEventBus::Instance().EmitVfx("spr_rumble_laser", x - 150.0f, y - 120.0f, 1.8f, 30);
                }
                if (t >= 510) {
                    jumpTimes_ = 0;
                    ChangeState(world, BossState::Idle);
                }
                break;
            case BossState::Skill3:
                spriteName = "spr_rumble_skill_3";
                if (t == 70) {
                    for (int dc = -1; dc <= 0; ++dc) {
                        for (int dr = -1; dr <= 0; ++dr) {
                            BossDestroyCellCards(world, targetCol_ + dc, targetRow_ + dr,
                                                 false, false, false);
                        }
                    }
                }
                if (t >= 119) {
                    ++jumpTimes_;
                    ChangeState(world, BossState::Idle);
                }
                break;
            case BossState::Death:
                spriteName = "spr_rumble_death";
                break;
            default:
                break;
        }
    }

private:
    struct RumbleMissile {
        int targetCol = 0;
        int targetRow = 0;
        float x = 0.0f;
        float y = 0.0f;
        int state = 0;
        int timer = 0;
    };

    int jumpTimes_ = 0;
    int waitTime_ = 0;
    float xMoveSpeed_ = 0.0f;
    float yMoveSpeed_ = 0.0f;
    int targetCol_ = -1;
    int targetRow_ = -1;
    std::vector< std::pair<int, int> > available_;
    std::vector<RumbleMissile> missiles_;
};

// ============================================================================
// 3. BOSS: abyss_pharaoh (深渊法老, 35,000 HP — hole/scarab, bandages, coffins)
// ============================================================================
class AbyssPharaohBoss final : public RefinedBossBase {
public:
    AbyssPharaohBoss() : RefinedBossBase("abyss_pharaoh", 35000.0f, TargetFeature::Land) {}

protected:
    void OnBossCreate(BattleWorld& world) override {
        skillCycle_ = 0;
        yMoveSpeed_ = 0.0f;
        moveTargetRow_ = -1;
        jumpTimes_ = 0;
        targets_.clear();
        holes_.clear();
        const int rows = std::max(1, world.GetRows());
        gridRow = ClampIndex(gridRow, 0, rows - 1);
        const WorldPos p = world.GridToWorld(10, gridRow);
        x = p.x - 80.0f;
        y = p.y + 30.0f;
        const GridCoord gc = world.WorldToGrid(x, y);
        gridCol = gc.col;
        gridRow = ClampIndex(gc.row, 0, rows - 1);
        bossState = BossState::Appear;
        observedState_ = BossState::Appear;
        timer = 0;
        drawAlpha = 1.0f;
        spriteName = "spr_abyss_pharaoh_appear";
    }

    void OnEnterState(BattleWorld& world, BossState s) override {
        (void)world;
        switch (s) {
            case BossState::Appear: spriteName = "spr_abyss_pharaoh_appear"; break;
            case BossState::Idle: spriteName = "spr_abyss_pharaoh_idle"; break;
            case BossState::Skill1: spriteName = "spr_abyss_pharaoh_skill_3"; jumpTimes_ = 0; break;
            case BossState::Skill2: spriteName = "spr_abyss_pharaoh_skill_2"; jumpTimes_ = 0; break;
            case BossState::Skill3: spriteName = "spr_abyss_pharaoh_skill_1"; jumpTimes_ = 0; break;
            case BossState::Move: spriteName = "spr_abyss_pharaoh_idle"; break;
            case BossState::Death: spriteName = "spr_abyss_pharaoh_death"; break;
            default: break;
        }
    }

    void UpdateOngoing(BattleWorld& world) override {
        for (size_t i = 0; i < holes_.size();) {
            Hole& h = holes_[i];
            ++h.timer;
            if (!h.spawned && h.timer >= 50) {
                h.spawned = true;
                const EntityId eid = world.SpawnEnemy("pharaoh_scarab", h.row, h.x - 15.0f, 1.0f);
                if (EnemyBase* e = world.FindEnemy(eid)) {
                    if (e->enemyId == "pharaoh_scarab") {
                        static_cast<PharaohScarabEnemy*>(e)->Configure(world, h.x - 15.0f,
                                                                       h.y + 10.0f, h.col, h.row);
                    }
                }
            }
            if (h.timer >= 120) {
                holes_.erase(holes_.begin() + static_cast<long>(i));
            } else {
                ++i;
            }
        }
    }

    void OnStepBoss(BattleWorld& world) override {
        const int t = timer;
        switch (bossState) {
            case BossState::Appear:
                spriteName = "spr_abyss_pharaoh_appear";
                if (t >= 289) {
                    ChangeState(world, BossState::Idle);
                }
                break;
            case BossState::Idle:
                spriteName = "spr_abyss_pharaoh_idle";
                if (t >= 180) {
                    if (skillCycle_ == 0) {
                        ChangeState(world, BossState::Skill3);
                    } else if (skillCycle_ == 1) {
                        ChangeState(world, BossState::Skill1);
                    } else {
                        ChangeState(world, BossState::Skill2);
                    }
                }
                break;
            case BossState::Skill3: {
                spriteName = "spr_abyss_pharaoh_skill_1";
                if (t == 35 + 120 * jumpTimes_) {
                    const int rows = std::max(1, world.GetRows());
                    const int cols = std::max(1, world.GetCols());
                    std::vector<int> landRows;
                    const int maxRow = std::max(0, rows - 2);
                    for (int r = 0; r <= maxRow; ++r) {
                        if (!IsRowWater(world, r)) {
                            landRows.push_back(r);
                        }
                    }
                    if (landRows.empty()) {
                        for (int r = 0; r <= maxRow; ++r) {
                            landRows.push_back(r);
                        }
                    }
                    const int holeRow = landRows[static_cast<size_t>(
                        world.NextRandomInt(0, static_cast<int>(landRows.size()) - 1))];
                    const int colLo = ClampIndex(7, 0, cols - 1);
                    const int colHi = ClampIndex(8, colLo, cols - 1);
                    const int holeCol = world.NextRandomInt(colLo, colHi);
                    const WorldPos hp = world.GridToWorld(holeCol, holeRow);
                    BossDestroyCellCards(world, holeCol, holeRow, false, false, false);
                    Hole h;
                    h.x = hp.x;
                    h.y = hp.y;
                    h.col = holeCol;
                    h.row = holeRow;
                    h.timer = 0;
                    h.spawned = false;
                    holes_.push_back(h);
                    BattleEventBus::Instance().EmitVfx("spr_mouse_hole", hp.x, hp.y, 1.8f, 60);
                    ++jumpTimes_;
                }
                if (t >= 479) {
                    ++skillCycle_;
                    StartRowMove(world);
                    jumpTimes_ = 0;
                }
                break;
            }
            case BossState::Skill1: {
                spriteName = "spr_abyss_pharaoh_skill_3";
                if (t == 1) {
                    SelectDistinctCells(world, 6, 0, world.GetCols() - 1,
                                        0, world.GetRows() - 1, targets_);
                    jumpTimes_ = 0;
                }
                if (t == 60 || t == 65 || t == 70 ||
                    t == 145 || t == 150 || t == 155) {
                    if (jumpTimes_ >= 0 && jumpTimes_ < static_cast<int>(targets_.size())) {
                        const int col = targets_[static_cast<size_t>(jumpTimes_)].first;
                        const int row = targets_[static_cast<size_t>(jumpTimes_)].second;
                        const WorldPos p = world.GridToWorld(col, row);
                        BossDestroyCellCards(world, col, row, false, false, false);
                        const EntityId bid = world.SpawnEnemy("pharaoh_bandage", row, p.x, 1.0f);
                        if (EnemyBase* be = world.FindEnemy(bid)) {
                            be->x = p.x;
                            be->y = p.y + 15.0f;
                            be->gridCol = col;
                            be->gridRow = row;
                        }
                    }
                    ++jumpTimes_;
                }
                if (t >= 169) {
                    ++skillCycle_;
                    StartRowMove(world);
                    jumpTimes_ = 0;
                }
                break;
            }
            case BossState::Skill2: {
                spriteName = "spr_abyss_pharaoh_skill_2";
                if (t == 1) {
                    const int cols = std::max(1, world.GetCols());
                    const int colLo = ClampIndex(4, 0, cols - 1);
                    const int colHi = ClampIndex(8, colLo, cols - 1);
                    SelectDistinctCells(world, 4, colLo, colHi,
                                        0, world.GetRows() - 1, targets_);
                    jumpTimes_ = 0;
                }
                if (t == 51 + 110 * jumpTimes_ && jumpTimes_ < 4) {
                    if (jumpTimes_ < static_cast<int>(targets_.size())) {
                        const int col = targets_[static_cast<size_t>(jumpTimes_)].first;
                        const int row = targets_[static_cast<size_t>(jumpTimes_)].second;
                        const WorldPos p = world.GridToWorld(col, row);
                        BossDestroyCellCards(world, col, row, false, false, false);
                        const EntityId cid = world.SpawnEnemy("pharaoh_coffin", row, p.x, 1.0f);
                        if (EnemyBase* ce = world.FindEnemy(cid)) {
                            ce->x = p.x;
                            ce->y = p.y - 40.0f;
                            ce->gridCol = col;
                            ce->gridRow = row;
                        }
                    }
                    ++jumpTimes_;
                }
                if (jumpTimes_ >= 4) {
                    skillCycle_ = 0;
                    jumpTimes_ = 0;
                    StartRowMove(world);
                }
                break;
            }
            case BossState::Move:
                spriteName = "spr_abyss_pharaoh_idle";
                y += yMoveSpeed_;
                if (t >= 180) {
                    ChangeState(world, BossState::Idle);
                }
                break;
            case BossState::Death:
                spriteName = "spr_abyss_pharaoh_death";
                break;
            default:
                break;
        }
    }

private:
    struct Hole {
        float x = 0.0f;
        float y = 0.0f;
        int col = 0;
        int row = 0;
        int timer = 0;
        bool spawned = false;
    };

    void StartRowMove(BattleWorld& world) {
        const int rows = std::max(1, world.GetRows());
        moveTargetRow_ = world.NextRandomInt(0, rows - 1);
        const WorldPos land = world.GridToWorld(10, moveTargetRow_);
        yMoveSpeed_ = (land.y + 33.0f - y) / 180.0f;
        ChangeState(world, BossState::Move);
    }

    int skillCycle_ = 0;
    float yMoveSpeed_ = 0.0f;
    int moveTargetRow_ = -1;
    int jumpTimes_ = 0;
    std::vector< std::pair<int, int> > targets_;
    std::vector<Hole> holes_;
};

// ============================================================================
// 4. BOSS: pink_paul (粉红保罗, 25,000 HP — Water, ink missiles & tentacle cross)
// ============================================================================
class PinkPaulBoss final : public RefinedBossBase {
public:
    PinkPaulBoss() : RefinedBossBase("pink_paul", 25000.0f, TargetFeature::Water) {}

protected:
    void OnBossCreate(BattleWorld& world) override {
        skillChoose_ = 25;
        skillCount_ = 1;
        waitTime_ = 300;
        bullets_.clear();
        effects_.clear();
        available_.clear();
        feature = TargetFeature::Water;
        const int row = PickWaterRow(world);
        const int col = ClampIndex(8, 0, std::max(0, world.GetCols() - 1));
        const WorldPos p = world.GridToWorld(col, row);
        x = p.x - 80.0f;
        y = p.y + 30.0f;
        const GridCoord gc = world.WorldToGrid(x, y);
        gridCol = gc.col;
        gridRow = row;
        bossState = BossState::Appear;
        observedState_ = BossState::Appear;
        timer = 0;
        drawAlpha = 1.0f;
        spriteName = "spr_pink_paul_appear";
    }

    void OnEnterState(BattleWorld& world, BossState s) override {
        (void)world;
        switch (s) {
            case BossState::Appear: spriteName = "spr_pink_paul_appear"; drawAlpha = 1.0f; break;
            case BossState::Idle: spriteName = "spr_pink_paul_idle"; break;
            case BossState::Skill1: spriteName = "spr_pink_paul_skill_1"; available_.clear(); break;
            case BossState::Skill2: spriteName = "spr_pink_paul_skill_2"; break;
            case BossState::Disappear: spriteName = "spr_pink_paul_disappear"; break;
            case BossState::Death: spriteName = "spr_pink_paul_death"; break;
            default: break;
        }
    }

    void UpdateOngoing(BattleWorld& world) override {
        for (size_t i = 0; i < bullets_.size();) {
            PaulBullet& b = bullets_[i];
            b.x += b.moveSpeed;
            b.y -= b.cvspeed;
            bool remove = false;
            if (b.x > 2200.0f || b.y > 1200.0f || b.x < -200.0f || b.y < -200.0f) {
                remove = true;
            }
            const WorldPos tp = world.GridToWorld(b.targetCol, b.targetRow);
            if (b.x >= tp.x - 10.0f && b.x <= tp.x + 10.0f) {
                PaulEffect ef;
                ef.col = b.targetCol;
                ef.row = b.targetRow;
                ef.x = tp.x + 30.0f;
                ef.y = tp.y - 30.0f;
                ef.timer = 0;
                effects_.push_back(ef);
                BattleEventBus::Instance().EmitVfx("spr_pink_paul_bullet_effect", ef.x, ef.y, 1.8f, 11);
                remove = true;
            }
            if (remove) {
                bullets_.erase(bullets_.begin() + static_cast<long>(i));
            } else {
                ++i;
            }
        }
        for (size_t i = 0; i < effects_.size();) {
            PaulEffect& ef = effects_[i];
            ++ef.timer;
            if (ef.timer >= 11) {
                BossDestroyCellCards(world, ef.col, ef.row, true, false, false);
                effects_.erase(effects_.begin() + static_cast<long>(i));
            } else {
                ++i;
            }
        }
    }

    void OnStepBoss(BattleWorld& world) override {
        const int t = timer;
        switch (bossState) {
            case BossState::Appear:
                spriteName = "spr_pink_paul_appear";
                if (t == 1) {
                    BossDestroyCellCards(world, gridCol, gridRow, false, false, false);
                    BattleEventBus::Instance().EmitSfx("snd_enter_water", 0.85f);
                    BattleEventBus::Instance().EmitVfx("spr_enter_water_effect", x, y + 18.0f, 2.0f, 24);
                }
                if (t >= 69) {
                    ChangeState(world, BossState::Idle);
                }
                break;
            case BossState::Idle:
                spriteName = "spr_pink_paul_idle";
                if (t >= waitTime_) {
                    if (skillChoose_ <= 50) {
                        ChangeState(world, BossState::Skill1);
                    } else {
                        ChangeState(world, BossState::Skill2);
                    }
                }
                break;
            case BossState::Skill1:
                spriteName = "spr_pink_paul_skill_1";
                if (t == 1) {
                    available_ = CollectCardCells(world, 0, world.GetCols() - 2,
                                                  0, world.GetRows() - 2);
                }
                if (t % 90 == 30 && !available_.empty()) {
                    const int pick = world.NextRandomInt(0, static_cast<int>(available_.size()) - 1);
                    const std::pair<int, int> cell = available_[static_cast<size_t>(pick)];
                    available_.erase(available_.begin() + pick);
                    const WorldPos tp = world.GridToWorld(cell.first, cell.second);
                    PaulBullet b;
                    b.targetCol = cell.first;
                    b.targetRow = cell.second;
                    b.x = x - 60.0f;
                    b.y = y - 180.0f;
                    b.moveSpeed = (tp.x - b.x) / 90.0f;
                    b.cvspeed = -(tp.y - b.y) / 90.0f;
                    bullets_.push_back(b);
                }
                if (t >= 359) {
                    ChangeState(world, BossState::Disappear);
                }
                break;
            case BossState::Skill2:
                spriteName = "spr_pink_paul_skill_2";
                if (t == 39) {
                    for (int dc = -1; dc <= 1; ++dc) {
                        for (int dr = -1; dr <= 1; ++dr) {
                            if (std::abs(dc) + std::abs(dr) > 1) {
                                continue;
                            }
                            BossDestroyCellCards(world, gridCol + dc, gridRow + dr, true, false, false);
                        }
                    }
                }
                if (t >= 195) {
                    ChangeState(world, BossState::Disappear);
                }
                break;
            case BossState::Disappear:
                spriteName = "spr_pink_paul_disappear";
                if (t == 44) {
                    drawAlpha = 0.0f;
                }
                if (t >= 210) {
                    const int cols = std::max(1, world.GetCols());
                    const bool even = ((skillCount_ % 2) == 0);
                    int col = 8;
                    if (even) {
                        skillChoose_ = 25;
                        waitTime_ = 300;
                        col = ClampIndex(8, 0, cols - 1);
                    } else {
                        skillChoose_ = 75;
                        waitTime_ = 180;
                        const int lo = ClampIndex(2, 0, cols - 1);
                        const int hi = ClampIndex(6, lo, cols - 1);
                        col = world.NextRandomInt(lo, hi);
                    }
                    ++skillCount_;
                    const int row = PickWaterRow(world);
                    const WorldPos p = world.GridToWorld(col, row);
                    x = p.x - 80.0f;
                    y = p.y + 30.0f;
                    drawAlpha = 1.0f;
                    gridCol = world.WorldToGrid(x, y).col;
                    gridRow = row;
                    ChangeState(world, BossState::Appear);
                }
                break;
            case BossState::Death:
                spriteName = "spr_pink_paul_death";
                break;
            default:
                break;
        }
    }

private:
    struct PaulBullet {
        int targetCol = 0;
        int targetRow = 0;
        float x = 0.0f;
        float y = 0.0f;
        float moveSpeed = 0.0f;
        float cvspeed = 0.0f;
    };
    struct PaulEffect {
        int col = 0;
        int row = 0;
        float x = 0.0f;
        float y = 0.0f;
        int timer = 0;
    };

    int skillChoose_ = 25;
    int skillCount_ = 1;
    int waitTime_ = 300;
    std::vector<PaulBullet> bullets_;
    std::vector<PaulEffect> effects_;
    std::vector< std::pair<int, int> > available_;
};

// ============================================================================
// 5. BOSS: blonde_mary (金发玛丽, 30,000 HP — dash crush, sleep, boomerang)
// ============================================================================
class BlondeMaryBoss final : public RefinedBossBase {
public:
    BlondeMaryBoss() : RefinedBossBase("blonde_mary", 30000.0f, TargetFeature::Land) {}

    void OnDie(BattleWorld& world) override {
        WakeAwakeCards(world);
        RefinedBossBase::OnDie(world);
    }

protected:
    void OnBossDeathStart(BattleWorld& world) override {
        WakeAwakeCards(world);
    }

    void OnBossCreate(BattleWorld& world) override {
        skillCount_ = 0;
        jumpTimes_ = 0;
        awakeCards_.clear();
        boomerang_.active = false;
        const int rows = std::max(1, world.GetRows());
        const int row = world.NextRandomInt(0, rows - 1);
        const WorldPos p = world.GridToWorld(4, row);
        x = p.x - 80.0f;
        y = p.y + 30.0f;
        const GridCoord gc = world.WorldToGrid(x, y);
        gridCol = gc.col;
        gridRow = row;
        bossState = BossState::Appear;
        observedState_ = BossState::Appear;
        timer = 0;
        drawAlpha = 1.0f;
        spriteName = "spr_blonde_mary_appear";
    }

    void OnEnterState(BattleWorld& world, BossState s) override {
        (void)world;
        switch (s) {
            case BossState::Appear: spriteName = "spr_blonde_mary_appear"; drawAlpha = 1.0f; break;
            case BossState::Idle: spriteName = "spr_blonde_mary_idle"; break;
            case BossState::Skill1: spriteName = "spr_blonde_mary_skill_1_forward"; jumpTimes_ = 0; break;
            case BossState::Skill2: spriteName = "spr_blonde_mary_skill_2_ready"; break;
            case BossState::Skill3: spriteName = "spr_blonde_mary_skill_3"; jumpTimes_ = 0; break;
            case BossState::Disappear: spriteName = "spr_blonde_mary_disappear"; break;
            case BossState::Death: spriteName = "spr_blonde_mary_death"; break;
            default: break;
        }
    }

    void UpdateOngoing(BattleWorld& world) override {
        if (!boomerang_.active) {
            return;
        }
        ++boomerang_.timer;
        const float angle = 2.4f * -static_cast<float>(boomerang_.timer + 15) * 3.14159265f / 180.0f;
        boomerang_.x = boomerang_.centerX + 214.0f * std::cos(angle);
        boomerang_.y = boomerang_.centerY + 214.0f * std::sin(angle);
        if (boomerang_.timer % 9 == 0) {
            const int idx = boomerang_.timer / 9;
            if (idx >= 0 && idx < 16) {
                const int col = kBoomerangErase[idx][0];
                const int row = kBoomerangErase[idx][1];
                BossDestroyCellCards(world, col, row, false, false, true);
                const WorldPos p = world.GridToWorld(col, row);
                BattleEventBus::Instance().EmitVfx("spr_coke_bomb_explode", p.x, p.y, 1.15f, 16);
            }
        }
        if (boomerang_.timer >= 135) {
            boomerang_.active = false;
        }
    }

    void OnStepBoss(BattleWorld& world) override {
        const int t = timer;
        switch (bossState) {
            case BossState::Appear:
                spriteName = "spr_blonde_mary_appear";
                drawAlpha = 1.0f;
                if (t == 1) {
                    BossDestroyCellCards(world, gridCol, gridRow, false, false, true);
                }
                if (t >= 84) {
                    BossState next = BossState::Skill1;
                    if (skillCount_ == 0 || skillCount_ == 2) {
                        next = BossState::Skill1;
                    } else if (skillCount_ == 1) {
                        next = BossState::Skill3;
                    } else {
                        next = BossState::Skill2;
                    }
                    ++skillCount_;
                    if (skillCount_ >= 4) {
                        skillCount_ = 0;
                    }
                    ChangeState(world, next);
                }
                break;
            case BossState::Idle:
                spriteName = "spr_blonde_mary_idle";
                if (t >= 300) {
                    ChangeState(world, BossState::Disappear);
                }
                break;
            case BossState::Skill1:
                if (t <= 90) {
                    spriteName = "spr_blonde_mary_skill_1_forward";
                    x -= 4.0f;
                } else {
                    spriteName = "spr_blonde_mary_skill_1_backward";
                    x += 4.0f;
                }
                {
                    const int targetCol = std::abs(3 - jumpTimes_);
                    if (t == 20 * jumpTimes_ + 1 && targetCol < 4) {
                        BossDestroyCellCards(world, targetCol, gridRow, false, false, true);
                        ++jumpTimes_;
                    }
                }
                if (t >= 180) {
                    jumpTimes_ = 0;
                    ChangeState(world, BossState::Disappear);
                }
                break;
            case BossState::Skill2:
                if (t <= 24) {
                    spriteName = "spr_blonde_mary_skill_2_ready";
                } else {
                    spriteName = "spr_blonde_mary_skill_2";
                }
                if (t == 24) {
                    awakeCards_.clear();
                    for (const auto& up : world.GetCards()) {
                        CardBase* c = up.get();
                        if (c == nullptr || !c->alive || c->hp <= 0.0f) {
                            continue;
                        }
                        if (c->cardId == "player" || c->state == CardState::Sleep) {
                            continue;
                        }
                        c->state = CardState::Sleep;
                        awakeCards_.push_back(c->id);
                    }
                }
                if (t >= 325) {
                    WakeAwakeCards(world);
                    jumpTimes_ = 0;
                    ChangeState(world, BossState::Idle);
                }
                break;
            case BossState::Skill3:
                spriteName = "spr_blonde_mary_skill_3";
                if (t == 28) {
                    boomerang_.active = true;
                    boomerang_.timer = 0;
                    boomerang_.centerX = x - 214.0f;
                    boomerang_.centerY = y - 60.0f;
                    boomerang_.x = x + 45.0f;
                    boomerang_.y = y - 45.0f;
                }
                if (t >= 189) {
                    jumpTimes_ = 0;
                    ChangeState(world, BossState::Idle);
                }
                break;
            case BossState::Disappear:
                spriteName = "spr_blonde_mary_disappear";
                if (t == 89) {
                    drawAlpha = 0.0f;
                }
                if (t >= 240) {
                    const int rows = std::max(1, world.GetRows());
                    int col = 4;
                    int row = world.NextRandomInt(0, rows - 1);
                    if (skillCount_ == 1) {
                        col = 9;
                        row = ClampIndex(3, 0, rows - 1);
                    } else if (skillCount_ == 3) {
                        col = 9;
                    } else {
                        col = 4;
                    }
                    const WorldPos p = world.GridToWorld(col, row);
                    x = p.x - 80.0f;
                    y = p.y + 30.0f;
                    drawAlpha = 1.0f;
                    gridCol = world.WorldToGrid(x, y).col;
                    gridRow = row;
                    ChangeState(world, BossState::Appear);
                }
                break;
            case BossState::Death:
                spriteName = "spr_blonde_mary_death";
                break;
            default:
                break;
        }
    }

private:
    struct Boomerang {
        float x = 0.0f;
        float y = 0.0f;
        float centerX = 0.0f;
        float centerY = 0.0f;
        int timer = 0;
        bool active = false;
    };

    void WakeAwakeCards(BattleWorld& world) {
        for (EntityId cid : awakeCards_) {
            CardBase* c = world.FindCard(cid);
            if (c == nullptr) {
                continue;
            }
            c->awakeBuffTimer = std::max(c->awakeBuffTimer, 5);
            c->state = CardState::Idle;
        }
        awakeCards_.clear();
    }

    static constexpr int kBoomerangErase[16][2] = {
        {8, 3}, {8, 2}, {7, 2}, {7, 1},
        {6, 1}, {5, 1}, {5, 2}, {4, 2},
        {4, 3}, {4, 4}, {5, 4}, {5, 5},
        {6, 5}, {7, 5}, {7, 4}, {8, 4},
    };

    int skillCount_ = 0;
    int jumpTimes_ = 0;
    std::vector<EntityId> awakeCards_;
    Boomerang boomerang_;
};

// ============================================================================
// 6. BOSS: pete (钢爪皮特, 40,000 HP — 3x3 crush, claws, missiles & spikes)
// ============================================================================
class PeteBoss final : public RefinedBossBase {
public:
    PeteBoss() : RefinedBossBase("pete", 40000.0f, TargetFeature::Land) {}

protected:
    void OnBossCreate(BattleWorld& world) override {
        skillCount_ = 0;
        missiles_.clear();
        const int rows = std::max(1, world.GetRows());
        const int cols = std::max(1, world.GetCols());
        const int row = world.NextRandomInt(0, rows - 1);
        const int lo = ClampIndex(2, 0, cols - 1);
        const int hi = ClampIndex(6, lo, cols - 1);
        const int col = world.NextRandomInt(lo, hi);
        const WorldPos p = world.GridToWorld(col, row);
        x = p.x - 80.0f;
        y = p.y + 30.0f;
        const GridCoord gc = world.WorldToGrid(x, y);
        gridCol = gc.col;
        gridRow = row;
        bossState = BossState::Appear;
        observedState_ = BossState::Appear;
        timer = 0;
        drawAlpha = 1.0f;
        spriteName = "spr_pete_appear";
    }

    void OnEnterState(BattleWorld& world, BossState s) override {
        (void)world;
        switch (s) {
            case BossState::Appear: spriteName = "spr_pete_appear"; drawAlpha = 1.0f; break;
            case BossState::Idle: spriteName = "spr_pete_idle"; break;
            case BossState::Skill1: spriteName = "spr_pete_skill_1"; break;
            case BossState::Skill2: spriteName = "spr_pete_skill_2"; break;
            case BossState::Skill3: spriteName = "spr_pete_skill_3"; break;
            case BossState::Skill4: spriteName = "spr_pete_skill_4_ready"; break;
            case BossState::Disappear: spriteName = "spr_pete_disappear"; drawAlpha = 1.0f; break;
            case BossState::Death: spriteName = "spr_pete_death"; break;
            default: break;
        }
    }

    void UpdateOngoing(BattleWorld& world) override {
        for (size_t i = 0; i < missiles_.size();) {
            PeteMissile& m = missiles_[i];
            ++m.timer;
            bool remove = false;
            if (m.state == 0) {
                m.y -= 15.0f;
                if (m.y <= -200.0f) {
                    const WorldPos tp = world.GridToWorld(m.col, m.row);
                    m.x = tp.x;
                    m.y = tp.y - 1080.0f;
                    m.state = 1;
                }
            }
            if (m.state == 1) {
                const WorldPos tp = world.GridToWorld(m.col, m.row);
                m.y += 15.0f;
                if (m.y >= tp.y) {
                    BossDestroyCellCards(world, m.col, m.row, false, true, false);
                    BattleEventBus::Instance().EmitVfx("spr_arno_bullet_effect", m.x, m.y, 1.5f, 24);
                    remove = true;
                }
            }
            if (remove) {
                missiles_.erase(missiles_.begin() + static_cast<long>(i));
            } else {
                ++i;
            }
        }
    }

    void OnStepBoss(BattleWorld& world) override {
        const int t = timer;
        switch (bossState) {
            case BossState::Appear:
                spriteName = "spr_pete_appear";
                if (t == 29) {
                    BossDestroyCellCards(world, gridCol, gridRow, false, true, false);
                }
                if (t >= 64) {
                    BossState next = BossState::Skill1;
                    if (skillCount_ == 0) {
                        next = BossState::Skill1;
                    } else if (skillCount_ == 1) {
                        next = BossState::Skill3;
                    } else if (skillCount_ == 2) {
                        next = BossState::Skill2;
                    } else {
                        next = BossState::Skill4;
                    }
                    ++skillCount_;
                    if (skillCount_ >= 4) {
                        skillCount_ = 0;
                    }
                    ChangeState(world, next);
                }
                break;
            case BossState::Idle:
                spriteName = "spr_pete_idle";
                if (t >= 300) {
                    ChangeState(world, BossState::Disappear);
                }
                break;
            case BossState::Skill1:
                spriteName = "spr_pete_skill_1";
                if (t == 30) {
                    for (int dc = -2; dc <= 0; ++dc) {
                        for (int dr = -1; dr <= 1; ++dr) {
                            BossDestroyCellCards(world, gridCol + dc, gridRow + dr,
                                                 false, true, false);
                        }
                    }
                }
                if (t >= 69) {
                    ChangeState(world, BossState::Disappear);
                }
                break;
            case BossState::Skill2:
                spriteName = "spr_pete_skill_2";
                if (t > 35 && ((t - 35) % 30) == 15 && t < 220) {
                    const int cols = std::max(1, world.GetCols());
                    const int rows = std::max(1, world.GetRows());
                    PeteMissile m;
                    m.col = world.NextRandomInt(0, cols - 1);
                    m.row = world.NextRandomInt(0, rows - 1);
                    m.x = x;
                    m.y = y - 285.0f;
                    m.state = 0;
                    m.timer = 0;
                    missiles_.push_back(m);
                }
                if (t >= 244) {
                    ChangeState(world, BossState::Idle);
                }
                break;
            case BossState::Skill3: {
                spriteName = "spr_pete_skill_3";
                if (t == 25) {
                    std::vector< std::pair<int, int> > cells;
                    const int cols = std::max(1, world.GetCols());
                    const int rows = std::max(1, world.GetRows());
                    SelectDistinctCells(world, 5, 0, ClampIndex(6, 0, cols - 1),
                                        0, rows - 1, cells);
                    const float scale = 1.0f + ((maxHp - 40000.0f) / 40000.0f) * 0.5f;
                    const float clawHp = 900.0f * scale;
                    for (const auto& cell : cells) {
                        const WorldPos p = world.GridToWorld(cell.first, cell.second);
                        const EntityId eid = world.SpawnEnemy("pete_claw", cell.second,
                                                              p.x + 10.0f, 1.0f);
                        if (EnemyBase* e = world.FindEnemy(eid)) {
                            if (e->enemyId == "pete_claw") {
                                static_cast<PeteClawEnemy*>(e)->Configure(
                                    world, p.x + 10.0f, p.y + 20.0f,
                                    cell.first, cell.second, clawHp);
                            }
                        }
                    }
                }
                if (t >= 84) {
                    ChangeState(world, BossState::Idle);
                }
                break;
            }
            case BossState::Skill4: {
                if (t <= 54) {
                    spriteName = "spr_pete_skill_4_ready";
                } else if (t >= 535) {
                    spriteName = "spr_pete_skill_4_ready";
                } else {
                    spriteName = "spr_pete_skill_4";
                }
                if (t == 24) {
                    const int rows = std::max(1, world.GetRows());
                    const float scale = 1.0f + ((maxHp - 40000.0f) / 40000.0f) * 0.5f;
                    const float spikeHp = 2500.0f * scale;
                    for (int r = 0; r < rows; ++r) {
                        const WorldPos rowPos = world.GridToWorld(gridCol - 1, r);
                        const float sx = x - 125.0f;
                        const float sy = rowPos.y + 25.0f;
                        const EntityId eid = world.SpawnEnemy("pete_spike", r, sx, 1.0f);
                        if (EnemyBase* e = world.FindEnemy(eid)) {
                            if (e->enemyId == "pete_spike") {
                                static_cast<PeteSpikeEnemy*>(e)->Configure(world, sx, sy, r, spikeHp);
                            }
                        }
                    }
                }
                if (t >= 589) {
                    ChangeState(world, BossState::Idle);
                }
                break;
            }
            case BossState::Disappear:
                spriteName = "spr_pete_disappear";
                if (t == 64) {
                    drawAlpha = 0.0f;
                }
                if (t >= 240) {
                    const int rows = std::max(1, world.GetRows());
                    const int cols = std::max(1, world.GetCols());
                    const int row = world.NextRandomInt(0, rows - 1);
                    int col = 6;
                    if (skillCount_ == 2) {
                        col = 9;
                    } else if (skillCount_ == 0) {
                        const int lo = ClampIndex(2, 0, cols - 1);
                        const int hi = ClampIndex(6, lo, cols - 1);
                        col = world.NextRandomInt(lo, hi);
                    } else {
                        col = 6;
                    }
                    const WorldPos p = world.GridToWorld(col, row);
                    x = p.x - 80.0f;
                    y = p.y + 30.0f;
                    drawAlpha = 1.0f;
                    gridCol = world.WorldToGrid(x, y).col;
                    gridRow = row;
                    ChangeState(world, BossState::Appear);
                }
                break;
            case BossState::Death:
                spriteName = "spr_pete_death";
                break;
            default:
                break;
        }
    }

private:
    struct PeteMissile {
        int col = 0;
        int row = 0;
        float x = 0.0f;
        float y = 0.0f;
        int state = 0;
        int timer = 0;
    };

    int skillCount_ = 0;
    std::vector<PeteMissile> missiles_;
};

// ============================================================================
// 7. BOSS: hells_messenger (地狱使者, 30,000 HP — ghost fire, mace, inhale, poop)
// ============================================================================
class HellsMessengerBoss final : public RefinedBossBase {
public:
    HellsMessengerBoss() : RefinedBossBase("hells_messenger", 30000.0f, TargetFeature::Land) {}

    void OnDie(BattleWorld& world) override {
        DestroyAllMaces(world);
        RefinedBossBase::OnDie(world);
    }

protected:
    void OnBossDeathStart(BattleWorld& world) override {
        DestroyAllMaces(world);
    }

    void OnBossCreate(BattleWorld& world) override {
        skillCount_ = 0;
        waitTime_ = 240;
        jumpTimes_ = 0;
        idleSpr_ = "spr_hells_messenger_idle";
        ghosts_.clear();
        available_.clear();
        summonedMaceId_ = kInvalidEntityId;
        targetCol_ = 4;
        targetRow_ = 3;
        tPosX_ = 0.0f;
        tPosY_ = 0.0f;
        xMove_ = 0.0f;
        yMoveSpeed_ = 0.0f;
        const int rows = std::max(1, world.GetRows());
        const int row = world.NextRandomInt(0, rows - 1);
        const WorldPos p = world.GridToWorld(10, row);
        x = p.x - 80.0f;
        y = p.y + 30.0f;
        const GridCoord gc = world.WorldToGrid(x, y);
        gridCol = gc.col;
        gridRow = row;
        bossState = BossState::Appear;
        observedState_ = BossState::Appear;
        timer = 0;
        drawAlpha = 1.0f;
        spriteName = "spr_hells_messenger_appear";
    }

    void OnEnterState(BattleWorld& world, BossState s) override {
        (void)world;
        switch (s) {
            case BossState::Appear: spriteName = "spr_hells_messenger_appear"; break;
            case BossState::Idle: spriteName = idleSpr_; break;
            case BossState::Skill1: spriteName = "spr_hells_messenger_skill_1"; jumpTimes_ = 0; break;
            case BossState::Skill2: spriteName = "spr_hells_messenger_skill_2_ready"; break;
            case BossState::Skill3: spriteName = "spr_hells_messenger_skill_3_ready"; available_.clear(); break;
            case BossState::Skill4: spriteName = "spr_hells_messenger_skill_4_ready"; break;
            case BossState::Disappear: spriteName = "spr_hells_messenger_disappear"; drawAlpha = 1.0f; break;
            case BossState::Death: spriteName = "spr_hells_messenger_death"; break;
            default: break;
        }
    }

    void UpdateOngoing(BattleWorld& world) override {
        for (size_t i = 0; i < ghosts_.size();) {
            Ghost& g = ghosts_[i];
            ++g.timer;
            bool remove = false;
            if (g.phase == 0) {
                if (g.timer >= 34) {
                    g.timer = 0;
                    g.phase = 1;
                }
            } else if (g.phase == 1) {
                g.y += g.yMove;
                if (g.timer >= 120) {
                    g.timer = 0;
                    g.phase = 2;
                }
            } else {
                if (g.timer >= 39) {
                    const EntityId eid = world.SpawnEnemy("ghost_mouse", g.row, g.x, 1.0f);
                    if (EnemyBase* e = world.FindEnemy(eid)) {
                        e->x = g.x;
                        e->y = world.GridToWorld(0, g.row).y + 33.0f;
                        e->gridRow = g.row;
                    }
                    remove = true;
                }
            }
            if (remove) {
                ghosts_.erase(ghosts_.begin() + static_cast<long>(i));
            } else {
                ++i;
            }
        }
    }

    void OnStepBoss(BattleWorld& world) override {
        const int t = timer;
        switch (bossState) {
            case BossState::Appear:
                spriteName = "spr_hells_messenger_appear";
                if (t == 29) {
                    BossState next = BossState::Skill1;
                    if (skillCount_ == 0) {
                        next = BossState::Skill1;
                    } else if (skillCount_ == 1) {
                        next = BossState::Skill2;
                    } else if (skillCount_ == 2) {
                        next = BossState::Skill3;
                    } else {
                        next = BossState::Skill4;
                    }
                    ++skillCount_;
                    if (skillCount_ >= 4) {
                        skillCount_ = 0;
                    }
                    ChangeState(world, next);
                }
                break;
            case BossState::Idle:
                spriteName = idleSpr_;
                if (t >= 240) {
                    BossState next = BossState::Disappear;
                    if (skillCount_ == 0) {
                        next = BossState::Skill1;
                    } else if (skillCount_ == 1) {
                        next = BossState::Skill2;
                    } else if (skillCount_ == 2) {
                        next = BossState::Skill3;
                    } else if (skillCount_ == 3) {
                        next = BossState::Skill4;
                    }
                    ++skillCount_;
                    if (skillCount_ >= 5) {
                        skillCount_ = 0;
                    }
                    ChangeState(world, next);
                }
                break;
            case BossState::Skill1: {
                spriteName = "spr_hells_messenger_skill_1";
                if (t == 1) {
                    const int rows = std::max(1, world.GetRows());
                    for (int i = 0; i < 5; ++i) {
                        const int targetRow = world.NextRandomInt(0, rows - 1);
                        const float tgY = world.GridToWorld(9, targetRow).y + 33.0f;
                        Ghost g;
                        g.x = x - 20.0f + 10.0f * static_cast<float>(i);
                        g.y = y;
                        g.yMove = (tgY - y) / 120.0f;
                        g.row = targetRow;
                        g.timer = 0;
                        g.phase = 0;
                        ghosts_.push_back(g);
                    }
                }
                if (t >= 214) {
                    jumpTimes_ = 0;
                    ChangeState(world, BossState::Idle);
                }
                break;
            }
            case BossState::Skill2:
                spriteName = "spr_hells_messenger_skill_2_ready";
                if (t == 33) {
                    const WorldPos tp = world.GridToWorld(4, 3);
                    const float sx = x - 75.0f;
                    const float sy = y - 45.0f;
                    const float scale = 1.0f + ((maxHp - 30000.0f) / 30000.0f) * 0.5f;
                    const float maceHp = 5000.0f * scale;
                    const EntityId eid = world.SpawnEnemy("messenger_mace", 3, sx, 1.0f);
                    if (EnemyBase* e = world.FindEnemy(eid)) {
                        if (e->enemyId == "messenger_mace") {
                            const float xs = (tp.x - sx) / 120.0f;
                            const float ys = (tp.y - sy) / 120.0f;
                            static_cast<MessengerMaceEnemy*>(e)->Configure(world, sx, sy, xs, ys, maceHp);
                        }
                    }
                    summonedMaceId_ = eid;
                }
                if (t >= 49) {
                    idleSpr_ = "spr_hells_messenger_skill_2_idle";
                    jumpTimes_ = 0;
                    ChangeState(world, BossState::Idle);
                }
                break;
            case BossState::Skill3:
                spriteName = (t <= 239) ? "spr_hells_messenger_skill_3_ready"
                                        : "spr_hells_messenger_skill_3";
                if (t == 1) {
                    available_ = CollectCardCells(world, 0, world.GetCols() - 2,
                                                  0, world.GetRows() - 2);
                }
                if (t == 240 + 30 * jumpTimes_ && jumpTimes_ < 4) {
                    if (!available_.empty()) {
                        const int pick = world.NextRandomInt(0, static_cast<int>(available_.size()) - 1);
                        const std::pair<int, int> cell = available_[static_cast<size_t>(pick)];
                        available_.erase(available_.begin() + pick);
                        BossDestroyCellCards(world, cell.first, cell.second, false, false, false);
                    }
                    ++jumpTimes_;
                }
                if (t >= 374) {
                    jumpTimes_ = 0;
                    ChangeState(world, BossState::Idle);
                }
                break;
            case BossState::Skill4:
                if (t <= 79) {
                    spriteName = "spr_hells_messenger_skill_4_ready";
                } else if (t <= 114) {
                    spriteName = "spr_hells_messenger_skill_4";
                } else {
                    spriteName = "spr_hells_messenger_skill_2_ready";
                }
                if (t == 1) {
                    const int rows = std::max(1, world.GetRows());
                    const int cols = std::max(1, world.GetCols());
                    targetRow_ = world.NextRandomInt(0, rows - 1);
                    const int lo = ClampIndex(1, 0, cols - 1);
                    const int hi = ClampIndex(5, lo, cols - 1);
                    targetCol_ = world.NextRandomInt(lo, hi);
                    const WorldPos tp = world.GridToWorld(targetCol_, targetRow_);
                    tPosX_ = tp.x;
                    tPosY_ = tp.y;
                    xMove_ = (tp.x - 100.0f - x) / 80.0f;
                    yMoveSpeed_ = (tp.y + 30.0f - y) / 80.0f;
                }
                if (t > 1 && t <= 80) {
                    x += xMove_;
                    y += yMoveSpeed_;
                }
                if (t == 129) {
                    BossDestroyCellCards(world, targetCol_, targetRow_, false, false, false);
                    const EntityId eid = world.SpawnEnemy("messenger_poop", targetRow_,
                                                          x + 90.0f, 1.0f);
                    if (EnemyBase* e = world.FindEnemy(eid)) {
                        if (e->enemyId == "messenger_poop") {
                            static_cast<MessengerPoopEnemy*>(e)->Configure(world, x + 90.0f, y);
                        }
                    }
                }
                if (t == 148) {
                    DestroyAllMaces(world);
                    idleSpr_ = "spr_hells_messenger_idle";
                }
                if (t >= 164) {
                    idleSpr_ = "spr_hells_messenger_idle";
                    jumpTimes_ = 0;
                    ChangeState(world, BossState::Idle);
                }
                break;
            case BossState::Disappear:
                spriteName = "spr_hells_messenger_disappear";
                if (t == 24) {
                    drawAlpha = 0.0f;
                }
                if (t >= 240) {
                    const int rows = std::max(1, world.GetRows());
                    const int row = world.NextRandomInt(0, rows - 1);
                    const WorldPos p = world.GridToWorld(10, row);
                    x = p.x - 80.0f;
                    y = p.y + 30.0f;
                    drawAlpha = 1.0f;
                    gridCol = world.WorldToGrid(x, y).col;
                    gridRow = row;
                    ChangeState(world, BossState::Appear);
                }
                break;
            case BossState::Death:
                spriteName = "spr_hells_messenger_death";
                break;
            default:
                break;
        }
    }

private:
    struct Ghost {
        float x = 0.0f;
        float y = 0.0f;
        float yMove = 0.0f;
        int row = 0;
        int timer = 0;
        int phase = 0;
    };

    void DestroyAllMaces(BattleWorld& world) {
        const size_t n = world.GetEnemies().size();
        for (size_t i = 0; i < n; ++i) {
            EnemyBase* e = world.GetEnemies()[i].get();
            if (e != nullptr && e->enemyId == "messenger_mace" && e->alive) {
                e->hp = 0.0f;
                e->alive = false;
            }
        }
        summonedMaceId_ = kInvalidEntityId;
    }

    int skillCount_ = 0;
    int waitTime_ = 240;
    int jumpTimes_ = 0;
    std::string idleSpr_ = "spr_hells_messenger_idle";
    std::vector<Ghost> ghosts_;
    std::vector< std::pair<int, int> > available_;
    EntityId summonedMaceId_ = kInvalidEntityId;
    int targetCol_ = 4;
    int targetRow_ = 3;
    float tPosX_ = 0.0f;
    float tPosY_ = 0.0f;
    float xMove_ = 0.0f;
    float yMoveSpeed_ = 0.0f;
};

// ============================================================================
// 8. BOSS: needle_baron (针头男爵, 30,000 HP — bats, syringe drain & blade)
// ============================================================================
class NeedleBaronBoss final : public RefinedBossBase {
public:
    NeedleBaronBoss() : RefinedBossBase("needle_baron", 30000.0f, TargetFeature::Land) {}

protected:
    void OnBossCreate(BattleWorld& world) override {
        skillCount_ = 0;
        waitTime_ = 240;
        jumpTimes_ = 0;
        xMove_ = 0.0f;
        yMove_ = 0.0f;
        targetCol_ = -1;
        targetRow_ = -1;
        tType_ = 0;
        available_.clear();
        bladeActive_ = false;
        bladeType_ = 0;
        bladeTimer_ = 0;
        const int rows = std::max(1, world.GetRows());
        const int row = world.NextRandomInt(0, rows - 1);
        const WorldPos p = world.GridToWorld(10, row);
        x = p.x - 80.0f;
        y = p.y + 30.0f;
        const GridCoord gc = world.WorldToGrid(x, y);
        gridCol = gc.col;
        gridRow = row;
        bossState = BossState::Appear;
        observedState_ = BossState::Appear;
        timer = 0;
        drawAlpha = 1.0f;
        spriteName = "spr_needle_baron_appear";
    }

    void OnEnterState(BattleWorld& world, BossState s) override {
        (void)world;
        switch (s) {
            case BossState::Appear: spriteName = "spr_needle_baron_appear"; break;
            case BossState::Idle: spriteName = "spr_needle_baron_idle"; break;
            case BossState::Skill1: spriteName = "spr_needle_baron_idle"; targetCol_ = -1; targetRow_ = -1; xMove_ = 0.0f; yMove_ = 0.0f; break;
            case BossState::Skill2: spriteName = "spr_needle_baron_idle"; break;
            case BossState::Skill3: spriteName = "spr_needle_baron_skill_3_ready"; break;
            case BossState::Disappear: spriteName = "spr_needle_baron_appear"; drawAlpha = 1.0f; break;
            case BossState::Death: spriteName = "spr_needle_baron_death"; break;
            default: break;
        }
    }

    void UpdateOngoing(BattleWorld& world) override {
        if (!bladeActive_) {
            return;
        }
        ++bladeTimer_;
        if (bladeTimer_ % 5 == 1) {
            const int idx = bladeTimer_ / 5;
            if (idx >= 0 && idx < 5) {
                const int rows = std::max(1, world.GetRows());
                const int cols = std::max(1, world.GetCols());
                const int col = ClampIndex(8 - idx, 0, cols - 1);
                const int rawRow = (bladeType_ == 0) ? idx : (rows - 1 - idx);
                const int row = ClampIndex(rawRow, 0, rows - 1);
                BossDestroyCellCards(world, col, row, false, false, false);
            }
        }
        if (bladeTimer_ >= 104) {
            bladeActive_ = false;
        }
    }

    void OnStepBoss(BattleWorld& world) override {
        const int t = timer;
        switch (bossState) {
            case BossState::Appear:
                spriteName = "spr_needle_baron_appear";
                if (t >= 69) {
                    ChangeState(world, BossState::Idle);
                }
                break;
            case BossState::Idle:
                spriteName = "spr_needle_baron_idle";
                if (t >= 240) {
                    BossState next = BossState::Skill3;
                    if (skillCount_ == 0) {
                        next = BossState::Skill3;
                    } else if (skillCount_ == 1) {
                        next = BossState::Skill1;
                    } else {
                        next = BossState::Skill2;
                    }
                    ++skillCount_;
                    if (skillCount_ >= 3) {
                        skillCount_ = 0;
                    }
                    ChangeState(world, next);
                }
                break;
            case BossState::Skill3: {
                if (t <= 145) {
                    spriteName = "spr_needle_baron_skill_3_ready";
                } else {
                    spriteName = "spr_needle_baron_skill_3";
                }
                if (t == 85) {
                    const int rows = std::max(1, world.GetRows());
                    const int cols = std::max(1, world.GetCols());
                    const int colHi = ClampIndex(6, 0, cols - 1);
                    for (int i = 0; i < 3; ++i) {
                        const int tgRow = world.NextRandomInt(0, rows - 1);
                        const int tgCol = world.NextRandomInt(0, colHi);
                        const WorldPos tg = world.GridToWorld(tgCol, tgRow);
                        const float sx = x - 60.0f + 10.0f * static_cast<float>(i);
                        const float sy = y - 75.0f;
                        const EntityId eid = world.SpawnEnemy("baron_bats", tgRow, sx, 1.0f);
                        if (EnemyBase* e = world.FindEnemy(eid)) {
                            if (e->enemyId == "baron_bats") {
                                const float xs = (tg.x - sx) / 120.0f;
                                const float ys = (tg.y + 33.0f - sy) / 120.0f;
                                static_cast<BaronBatsEnemy*>(e)->Configure(world, sx, sy, xs, ys, tgRow);
                            }
                        }
                    }
                }
                if (t >= 159) {
                    jumpTimes_ = 0;
                    ChangeState(world, BossState::Idle);
                }
                break;
            }
            case BossState::Skill1: {
                if (t <= 120) {
                    spriteName = "spr_needle_baron_idle";
                } else {
                    spriteName = "spr_needle_baron_skill_1";
                }
                if (t == 1) {
                    const int cols = std::max(1, world.GetCols());
                    const int rows = std::max(1, world.GetRows());
                    const int colLo = ClampIndex(2, 0, cols - 1);
                    const int colHi = ClampIndex(cols - 2, colLo, cols - 1);
                    const int rowHi = std::max(0, rows - 2);
                    available_ = CollectCardCells(world, colLo, colHi, 0, rowHi);
                    if (!available_.empty()) {
                        const int pick = world.NextRandomInt(0, static_cast<int>(available_.size()) - 1);
                        const std::pair<int, int> cell = available_[static_cast<size_t>(pick)];
                        targetCol_ = cell.first;
                        targetRow_ = cell.second;
                        const WorldPos tp = world.GridToWorld(targetCol_, targetRow_);
                        yMove_ = (tp.y + 33.0f - y) / 120.0f;
                        xMove_ = (tp.x + 80.0f - x) / 120.0f;
                    } else {
                        targetCol_ = -1;
                        targetRow_ = -1;
                        xMove_ = 0.0f;
                        yMove_ = 0.0f;
                    }
                }
                if (t > 1 && t <= 120) {
                    x += xMove_;
                    y += yMove_;
                }
                if (t == 120) {
                    BattleEventBus::Instance().EmitVfx("spr_baron_needle", x + 30.0f, y - 95.0f, 1.8f, 24);
                }
                if (t == 230) {
                    ApplyNeedleDrain(world);
                }
                if (t >= 245) {
                    jumpTimes_ = 0;
                    ChangeState(world, BossState::Idle);
                }
                break;
            }
            case BossState::Skill2:
                if (t <= 120) {
                    spriteName = "spr_needle_baron_idle";
                } else {
                    spriteName = "spr_needle_baron_skill_2";
                }
                if (t == 1) {
                    tType_ = world.NextRandomInt(0, 1);
                    const int rows = std::max(1, world.GetRows());
                    const int targetRow = (tType_ == 0) ? 0 : (rows - 1);
                    const WorldPos tp = world.GridToWorld(10, targetRow);
                    yMove_ = (tp.y + 33.0f - y) / 120.0f;
                    xMove_ = (tp.x - 80.0f - x) / 120.0f;
                }
                if (t > 1 && t <= 120) {
                    x += xMove_;
                    y += yMove_;
                }
                if (t == 163) {
                    bladeActive_ = true;
                    bladeType_ = tType_;
                    bladeTimer_ = 0;
                    BattleEventBus::Instance().EmitVfx("spr_baron_blade", x - 90.0f, y - 20.0f, 1.8f, 34);
                }
                if (t >= 169) {
                    jumpTimes_ = 0;
                    ChangeState(world, BossState::Idle);
                }
                break;
            case BossState::Disappear:
                spriteName = "spr_needle_baron_appear";
                if (t == 24) {
                    drawAlpha = 0.0f;
                }
                if (t >= 240) {
                    const int rows = std::max(1, world.GetRows());
                    const int row = world.NextRandomInt(0, rows - 1);
                    const WorldPos p = world.GridToWorld(10, row);
                    x = p.x - 80.0f;
                    y = p.y + 30.0f;
                    drawAlpha = 1.0f;
                    gridCol = world.WorldToGrid(x, y).col;
                    gridRow = row;
                    ChangeState(world, BossState::Appear);
                }
                break;
            case BossState::Death:
                spriteName = "spr_needle_baron_death";
                break;
            default:
                break;
        }
    }

private:
    void HealBoss(float ratio) {
        hp = std::min(maxHp, std::max(0.0f, hp + maxHp * ratio));
    }

    void ApplyNeedleDrain(BattleWorld& world) {
        bool infected = false;
        if (targetCol_ >= 0 && targetRow_ >= 0 && world.IsInsideGrid(targetCol_, targetRow_)) {
            GridCell* cell = world.GetCellMutable(targetCol_, targetRow_);
            if (cell != nullptr) {
                std::vector<EntityId> hitIds;
                for (int l = 0; l < 4; ++l) {
                    const EntityId cid = cell->cardLayers[static_cast<size_t>(l)];
                    if (cid == kInvalidEntityId) {
                        continue;
                    }
                    CardBase* c = world.FindCard(cid);
                    if (c == nullptr || !c->alive || c->hp <= 0.0f) {
                        continue;
                    }
                    if (c->invincible || c->layer == CardLayer::Floating) {
                        continue;
                    }
                    hitIds.push_back(cid);
                }
                for (EntityId cid : hitIds) {
                    CardBase* c = world.FindCard(cid);
                    if (c == nullptr) {
                        continue;
                    }
                    HealBoss(0.035f);
                    BattleEventBus::Instance().EmitVfx("spr_mouse_heal_effect", c->x, c->y, 1.5f, 24);
                    if (c->cardId == "player") {
                        BossDamagePlayerToTen(world, c);
                    } else {
                        c->OnDamaged(world, c->hp + 9999.0f);
                        if (c->hp <= 0.0f) {
                            c->alive = false;
                        }
                    }
                    infected = true;
                }
            }
        }
        if (infected) {
            const WorldPos tp = world.GridToWorld(targetCol_, targetRow_);
            const EntityId mid = world.SpawnEnemy("mummy_mouse", targetRow_, tp.x, 1.0f);
            if (EnemyBase* me = world.FindEnemy(mid)) {
                me->x = tp.x;
                me->y = tp.y + 33.0f;
                me->gridCol = targetCol_;
                me->gridRow = targetRow_;
            }
        } else {
            HealBoss(0.035f);
            BattleEventBus::Instance().EmitVfx("spr_mouse_heal_effect", x, y - 28.0f, 1.5f, 24);
        }
    }

    int skillCount_ = 0;
    int waitTime_ = 240;
    int jumpTimes_ = 0;
    float xMove_ = 0.0f;
    float yMove_ = 0.0f;
    int targetCol_ = -1;
    int targetRow_ = -1;
    int tType_ = 0;
    std::vector< std::pair<int, int> > available_;
    bool bladeActive_ = false;
    int bladeType_ = 0;
    int bladeTimer_ = 0;
};

// ============================================================================
// 9. BOSS: fog_julie (迷雾朱莉, 50,000 HP — fog, incendiary bomb, mass heal, buzz)
// ============================================================================
class FogJulieBoss final : public RefinedBossBase {
public:
    FogJulieBoss() : RefinedBossBase("fog_julie", 50000.0f, TargetFeature::Land) {}

    void OnDie(BattleWorld& world) override {
        KillSummonedBuzz(world);
        RefinedBossBase::OnDie(world);
    }

protected:
    void OnBossDeathStart(BattleWorld& world) override {
        KillSummonedBuzz(world);
    }

    void OnBossCreate(BattleWorld& world) override {
        skillCount_ = 0;
        waitTime_ = 240;
        jumpTimes_ = 0;
        fogSummoned_ = false;
        idleSpr_ = "spr_fog_julie_idle";
        idleAnim_ = 12;
        xMove_ = 0.0f;
        yMoveSpeed_ = 0.0f;
        summonedBuzzId_ = kInvalidEntityId;
        missileActive_ = false;
        targetCol_ = 0;
        targetRow_ = 0;
        tPosX_ = 0.0f;
        tPosY_ = 0.0f;
        const WorldPos p = world.GridToWorld(10, 0);
        x = p.x - 80.0f;
        y = p.y + 30.0f;
        const GridCoord gc = world.WorldToGrid(x, y);
        gridCol = gc.col;
        gridRow = 0;
        bossState = BossState::Appear;
        observedState_ = BossState::Appear;
        timer = 0;
        drawAlpha = 0.0f;
        spriteName = "spr_fog_julie_idle";
    }

    void OnEnterState(BattleWorld& world, BossState s) override {
        (void)world;
        switch (s) {
            case BossState::Appear: spriteName = "spr_fog_julie_idle"; drawAlpha = 0.0f; break;
            case BossState::Idle: spriteName = idleSpr_; drawAlpha = 1.0f; break;
            case BossState::Skill1: spriteName = "spr_fog_julie_skill_1"; drawAlpha = 1.0f; break;
            case BossState::Skill2: spriteName = "spr_fog_julie_skill_2"; drawAlpha = 1.0f; break;
            case BossState::Skill3: spriteName = "spr_fog_julie_skill_3"; drawAlpha = 1.0f; break;
            case BossState::Skill4: spriteName = "spr_fog_julie_skill_4"; drawAlpha = 1.0f; break;
            case BossState::Disappear: spriteName = "spr_pete_disappear"; drawAlpha = 1.0f; break;
            case BossState::Death: spriteName = "spr_fog_julie_death"; break;
            default: break;
        }
    }

    void UpdateOngoing(BattleWorld& world) override {
        if (!missileActive_) {
            return;
        }
        missile_.y += 5.0f;
        const WorldPos tp = world.GridToWorld(missile_.col, missile_.row);
        if (missile_.y >= tp.y) {
            for (int dc = -2; dc <= 2; ++dc) {
                BossDestroyCellCards(world, missile_.col + dc, missile_.row, false, true, false);
            }
            BattleEventBus::Instance().EmitVfx("spr_julie_incendiary_bomb_effect",
                                               missile_.x - 15.0f, missile_.y + 15.0f, 1.8f, 45);
            missileActive_ = false;
        }
    }

    void OnStepBoss(BattleWorld& world) override {
        const int t = timer;
        switch (bossState) {
            case BossState::Appear:
                spriteName = "spr_fog_julie_idle";
                drawAlpha = std::min(1.0f, static_cast<float>(t) / 50.0f);
                if (t >= 49) {
                    drawAlpha = 1.0f;
                    const int sc = skillCount_;
                    ++skillCount_;
                    if (skillCount_ >= 5) {
                        skillCount_ = 0;
                    }
                    BossState next = BossState::Skill1;
                    if (sc == 0) {
                        next = BossState::Skill1;
                    } else if (sc == 1) {
                        next = BossState::Skill4;
                    } else if (sc == 2) {
                        next = BossState::Skill2;
                    } else if (sc == 3) {
                        next = BossState::Skill3;
                    } else {
                        next = BossState::Skill4;
                    }
                    ChangeState(world, next);
                }
                break;
            case BossState::Idle:
                spriteName = idleSpr_;
                if (t >= 240) {
                    const int sc = skillCount_;
                    ++skillCount_;
                    if (skillCount_ >= 5) {
                        skillCount_ = 0;
                    }
                    BossState next = BossState::Skill1;
                    if (sc == 0) {
                        next = BossState::Skill1;
                    } else if (sc == 1) {
                        next = BossState::Skill4;
                    } else if (sc == 2) {
                        next = BossState::Skill3;
                    } else if (sc == 3) {
                        next = BossState::Skill2;
                    } else {
                        next = BossState::Skill4;
                    }
                    ChangeState(world, next);
                }
                break;
            case BossState::Skill1:
                spriteName = "spr_fog_julie_skill_1";
                if (!fogSummoned_) {
                    yMoveSpeed_ = (6.0f * kGridCellSizeY) / 240.0f;
                    y += yMoveSpeed_;
                    if ((t % 30) == 0 && jumpTimes_ < 7) {
                        const int rows = std::max(1, world.GetRows());
                        const int cols = std::max(1, world.GetCols());
                        const int r = ClampIndex(jumpTimes_, 0, rows - 1);
                        for (int c = 6; c < cols; ++c) {
                            world.SpawnMapObject("fog", c, r);
                        }
                        ++jumpTimes_;
                    }
                } else {
                    if (t == 1) {
                        const int rows = std::max(1, world.GetRows());
                        const int row = world.NextRandomInt(0, rows - 1);
                        const WorldPos tp = world.GridToWorld(9, row);
                        yMoveSpeed_ = (tp.y + 33.0f - y) / 240.0f;
                        xMove_ = (tp.x - 90.0f - x) / 240.0f;
                    }
                    if (t > 1) {
                        x += xMove_;
                        y += yMoveSpeed_;
                    }
                }
                if (t >= 240) {
                    fogSummoned_ = true;
                    jumpTimes_ = 0;
                    ChangeState(world, BossState::Idle);
                }
                break;
            case BossState::Skill4:
                if (t <= 120) {
                    spriteName = "spr_fog_julie_idle";
                } else {
                    spriteName = "spr_fog_julie_skill_4";
                }
                if (t == 1) {
                    const int rows = std::max(1, world.GetRows());
                    const int cols = std::max(1, world.GetCols());
                    const int lo = ClampIndex(3, 0, cols - 1);
                    const int hi = ClampIndex(7, lo, cols - 1);
                    const int col = world.NextRandomInt(lo, hi);
                    const int row = world.NextRandomInt(0, rows - 1);
                    const WorldPos tp = world.GridToWorld(col, row);
                    tPosX_ = tp.x;
                    tPosY_ = tp.y;
                    yMoveSpeed_ = (tp.y + 33.0f - y) / 120.0f;
                    xMove_ = (tp.x - 90.0f - x) / 120.0f;
                }
                if (t > 1 && t <= 120) {
                    x += xMove_;
                    y += yMoveSpeed_;
                }
                if (t == 150) {
                    missileActive_ = true;
                    missile_.x = x;
                    missile_.y = y - 75.0f;
                    missile_.col = gridCol;
                    missile_.row = gridRow;
                }
                if (t >= 179) {
                    jumpTimes_ = 0;
                    ChangeState(world, BossState::Idle);
                }
                break;
            case BossState::Skill3:
                if (t <= 120) {
                    spriteName = "spr_fog_julie_idle";
                } else if (t <= 204) {
                    spriteName = "spr_fog_julie_skill_2_ready";
                } else {
                    spriteName = "spr_fog_julie_skill_3";
                }
                if (t == 1) {
                    const int rows = std::max(1, world.GetRows());
                    const int row = world.NextRandomInt(0, rows - 1);
                    const WorldPos tp = world.GridToWorld(9, row);
                    yMoveSpeed_ = (tp.y + 33.0f - y) / 120.0f;
                    xMove_ = (tp.x - 90.0f - x) / 120.0f;
                }
                if (t > 1 && t <= 120) {
                    x += xMove_;
                    y += yMoveSpeed_;
                }
                if (t > 205 && (t % 95) == 45) {
                    HealAllAllies(world);
                }
                if (t >= 394) {
                    idleSpr_ = "spr_fog_julie_skill_2_idle";
                    idleAnim_ = 10;
                    jumpTimes_ = 0;
                    ChangeState(world, BossState::Idle);
                }
                break;
            case BossState::Skill2:
                if (t <= 189) {
                    spriteName = "spr_fog_julie_skill_2";
                } else {
                    spriteName = "spr_fog_julie_skill_2_return";
                }
                if (t == 95) {
                    EnemyBase* buzz = (summonedBuzzId_ != kInvalidEntityId)
                                          ? world.FindEnemy(summonedBuzzId_)
                                          : nullptr;
                    if (buzz == nullptr || !buzz->alive || buzz->hp <= 0.0f) {
                        const int rows = std::max(1, world.GetRows());
                        const int row = world.NextRandomInt(0, rows - 1);
                        const WorldPos p = world.GridToWorld(8, row);
                        const float sx = p.x - 80.0f;
                        const float sy = p.y + 33.0f;
                        const EntityId eid = world.SpawnEnemy("lieutenant_buzz", row, sx, 1.0f);
                        if (EnemyBase* b = world.FindEnemy(eid)) {
                            const float scaled = 2500.0f * (maxHp / 50000.0f);
                            b->x = sx;
                            b->y = sy;
                            b->gridCol = world.WorldToGrid(sx, sy).col;
                            b->gridRow = row;
                            b->hp = scaled;
                            b->maxHp = scaled;
                        }
                        summonedBuzzId_ = eid;
                    }
                }
                if (t >= 279) {
                    idleSpr_ = "spr_fog_julie_idle";
                    idleAnim_ = 12;
                    jumpTimes_ = 0;
                    ChangeState(world, BossState::Idle);
                }
                break;
            case BossState::Disappear:
                spriteName = "spr_pete_disappear";
                if (t == 64) {
                    drawAlpha = 0.0f;
                }
                if (t >= 240) {
                    const int rows = std::max(1, world.GetRows());
                    const int cols = std::max(1, world.GetCols());
                    const int row = world.NextRandomInt(0, rows - 1);
                    int col = 6;
                    if (skillCount_ == 2) {
                        col = 9;
                    } else if (skillCount_ == 0) {
                        const int lo = ClampIndex(2, 0, cols - 1);
                        const int hi = ClampIndex(6, lo, cols - 1);
                        col = world.NextRandomInt(lo, hi);
                    } else {
                        col = 6;
                    }
                    const WorldPos p = world.GridToWorld(col, row);
                    x = p.x - 80.0f;
                    y = p.y + 30.0f;
                    drawAlpha = 1.0f;
                    gridCol = world.WorldToGrid(x, y).col;
                    gridRow = row;
                    ChangeState(world, BossState::Appear);
                }
                break;
            case BossState::Death:
                spriteName = "spr_fog_julie_death";
                break;
            default:
                break;
        }
    }

private:
    struct JulieMissile {
        int col = 0;
        int row = 0;
        float x = 0.0f;
        float y = 0.0f;
    };

    void KillSummonedBuzz(BattleWorld& world) {
        if (summonedBuzzId_ != kInvalidEntityId) {
            if (EnemyBase* buzz = world.FindEnemy(summonedBuzzId_)) {
                if (buzz->alive) {
                    buzz->hp = 0.0f;
                    buzz->alive = false;
                }
            }
            summonedBuzzId_ = kInvalidEntityId;
        }
    }

    void HealAllAllies(BattleWorld& world) {
        const size_t n = world.GetEnemies().size();
        for (size_t i = 0; i < n; ++i) {
            EnemyBase* e = world.GetEnemies()[i].get();
            if (e == nullptr || !e->alive || e->hp <= 0.0f) {
                continue;
            }
            if (e->maxHp < 600.0f) {
                e->maxHp = 600.0f;
            }
            if (e->hp <= e->maxHp - 600.0f) {
                e->hp += 600.0f;
            } else {
                e->hp = e->maxHp;
            }
            BattleEventBus::Instance().EmitVfx("spr_mouse_heal_effect", e->x, e->y - 45.0f, 1.5f, 24);
        }
    }

    int skillCount_ = 0;
    int waitTime_ = 240;
    int jumpTimes_ = 0;
    bool fogSummoned_ = false;
    int idleAnim_ = 12;
    std::string idleSpr_ = "spr_fog_julie_idle";
    float xMove_ = 0.0f;
    float yMoveSpeed_ = 0.0f;
    int targetCol_ = 0;
    int targetRow_ = 0;
    float tPosX_ = 0.0f;
    float tPosY_ = 0.0f;
    EntityId summonedBuzzId_ = kInvalidEntityId;
    JulieMissile missile_;
    bool missileActive_ = false;
};

// ============================================================================
// Static Factory Registrations: All 58 Regular Enemies + 18 BOSSes (76 total)
// ============================================================================
FVM_REGISTER_ENEMY("normal_mouse", NormalMouse);
FVM_REGISTER_ENEMY("football_fan_mouse", FootballFanMouse);
FVM_REGISTER_ENEMY("iron_pan_mouse", IronPanMouse);
FVM_REGISTER_ENEMY("landlady_mouse", LandladyMouse);
FVM_REGISTER_ENEMY("minion_mouse", MinionMouse);
FVM_REGISTER_ENEMY("repairman_mouse", RepairmanLadderMouse);
FVM_REGISTER_ENEMY("paper_boat_mouse", PaperBoatMouse);
FVM_REGISTER_ENEMY("duck_mouse", DuckMouse);
FVM_REGISTER_ENEMY("tropical_fish_mouse", TropicalFishMouse);
FVM_REGISTER_ENEMY("lambo_mouse", LamboMouse);
FVM_REGISTER_ENEMY("butterfly_mouse", ButterflyMouse);
FVM_REGISTER_ENEMY("taro_toho_mouse", TaroTohoMouse);
FVM_REGISTER_ENEMY("water_taro_toho_mouse", WaterTaroTohoMouse);
FVM_REGISTER_ENEMY("assault_mouse", AssaultMouse);
FVM_REGISTER_ENEMY("roller_skating_mouse", RollerSkatingMouse);
FVM_REGISTER_ENEMY("giant_mouse", GiantMouse);
FVM_REGISTER_ENEMY("engineering_vehicle_mouse", EngineeringVehicleMouse);
FVM_REGISTER_ENEMY("garbage_track_mouse", CrusherTruckMouse);
FVM_REGISTER_ENEMY("mole", MoleMouse);
FVM_REGISTER_ENEMY("glider_mouse", GliderMouse);
FVM_REGISTER_ENEMY("bat_mouse", BatThiefMouse);
FVM_REGISTER_ENEMY("cucumber_paper_boat_mouse", CucumberPaperBoatMouse);
FVM_REGISTER_ENEMY("apple_duck_mouse", AppleDuckMouse);
FVM_REGISTER_ENEMY("egg_tropical_fish_mouse", EggTropicalFishMouse);
FVM_REGISTER_ENEMY("orange_prince_mouse", OrangePrinceMouse);
FVM_REGISTER_ENEMY("submarine_mouse", SubmarineMouse);
FVM_REGISTER_ENEMY("rowboat_mouse", RowboatMouse);
FVM_REGISTER_ENEMY("water_penguin_mouse", WaterPenguinMouse);
FVM_REGISTER_ENEMY("cucumber_normal_mouse", CucumberNormalMouse);
FVM_REGISTER_ENEMY("apple_football_fan_mouse", AppleFootballFanMouse);
FVM_REGISTER_ENEMY("egg_iron_pan_mouse", EggIronPanMouse);
FVM_REGISTER_ENEMY("tangerine_skateboard_mouse", TangerineSkateboardMouse);
FVM_REGISTER_ENEMY("shy_landlady_mouse", ShyLandladyMouse);
FVM_REGISTER_ENEMY("zombie_with_wallnut", WallnutRageZombieMouse);
FVM_REGISTER_ENEMY("caribbean_mouse", CaribbeanMouse);
FVM_REGISTER_ENEMY("penguin_mouse", PenguinMouse);
FVM_REGISTER_ENEMY("arson_mouse", ArsonMouse);
FVM_REGISTER_ENEMY("non_mainstream_mouse", DodgingDancerMouse);
FVM_REGISTER_ENEMY("flute_mouse", FluteMouse);
FVM_REGISTER_ENEMY("panda_mouse", PandaMouse);
FVM_REGISTER_ENEMY("can_mouse", CanJumperMouse);
FVM_REGISTER_ENEMY("dragon_boat_mouse", DragonBoatMouse);
FVM_REGISTER_ENEMY("flagship_mouse", FlagshipMouse);
FVM_REGISTER_ENEMY("thug_submarine_mouse", ThugSubmarineMouse);
FVM_REGISTER_ENEMY("kof_submarine_mouse", KofSubmarineMouse);
FVM_REGISTER_ENEMY("soar_mouse", SoarMouse);
FVM_REGISTER_ENEMY("jet_mouse", JetMouse);
FVM_REGISTER_ENEMY("dentist_mouse", DentistMouse);
FVM_REGISTER_ENEMY("sawblade_mouse", SawbladeMouse);
FVM_REGISTER_ENEMY("warrior_mouse", WarriorMouse);
FVM_REGISTER_ENEMY("naruto_mouse", NarutoMouse);
FVM_REGISTER_ENEMY("hazelnut_cannon_mouse", HazelnutCannonMouse);
FVM_REGISTER_ENEMY("landmine_vehicle_mouse", LandmineVehicleMouse);
FVM_REGISTER_ENEMY("waste_flying_mouse", WasteFlyingMouse);
FVM_REGISTER_ENEMY("airbrone_explosive_mouse", AirbroneExplosiveMouse);
FVM_REGISTER_ENEMY("priest_mouse", PriestMouse);
FVM_REGISTER_ENEMY("pope_mouse", PopeMouse);
FVM_REGISTER_ENEMY("wrestler_mouse", WrestlerMouse);

// 18 BOSSes
FVM_REGISTER_ENEMY("ice_residue", IceResidueBoss);
FVM_REGISTER_ENEMY("rumble", RumbleBoss);
FVM_REGISTER_ENEMY("abyss_pharaoh", AbyssPharaohBoss);
FVM_REGISTER_ENEMY("pink_paul", PinkPaulBoss);
FVM_REGISTER_ENEMY("blonde_mary", BlondeMaryBoss);
FVM_REGISTER_ENEMY("pete", PeteBoss);
FVM_REGISTER_ENEMY("hells_messenger", HellsMessengerBoss);
FVM_REGISTER_ENEMY("needle_baron", NeedleBaronBoss);
FVM_REGISTER_ENEMY("fog_julie", FogJulieBoss);

} // namespace

void RegisterPhase4EnemiesA() {
    // Unconditional idempotent full registration: 58 regular/elite enemies,
    // 7 BOSS sub-entities, 9 refined 1:1 BOSSes (#1-#9), and Stage 4A-2
    // full implementations for BOSSes #10-#18 + 10 sub-entities.
    auto& reg = BehaviorRegistry::Instance();

    // 58 regular / elite enemies
    reg.RegisterEnemy("normal_mouse", []() { return std::make_unique<NormalMouse>(); });
    reg.RegisterEnemy("football_fan_mouse", []() { return std::make_unique<FootballFanMouse>(); });
    reg.RegisterEnemy("iron_pan_mouse", []() { return std::make_unique<IronPanMouse>(); });
    reg.RegisterEnemy("landlady_mouse", []() { return std::make_unique<LandladyMouse>(); });
    reg.RegisterEnemy("minion_mouse", []() { return std::make_unique<MinionMouse>(); });
    reg.RegisterEnemy("repairman_mouse", []() { return std::make_unique<RepairmanLadderMouse>(); });
    reg.RegisterEnemy("paper_boat_mouse", []() { return std::make_unique<PaperBoatMouse>(); });
    reg.RegisterEnemy("duck_mouse", []() { return std::make_unique<DuckMouse>(); });
    reg.RegisterEnemy("tropical_fish_mouse", []() { return std::make_unique<TropicalFishMouse>(); });
    reg.RegisterEnemy("lambo_mouse", []() { return std::make_unique<LamboMouse>(); });
    reg.RegisterEnemy("butterfly_mouse", []() { return std::make_unique<ButterflyMouse>(); });
    reg.RegisterEnemy("taro_toho_mouse", []() { return std::make_unique<TaroTohoMouse>(); });
    reg.RegisterEnemy("water_taro_toho_mouse", []() { return std::make_unique<WaterTaroTohoMouse>(); });
    reg.RegisterEnemy("assault_mouse", []() { return std::make_unique<AssaultMouse>(); });
    reg.RegisterEnemy("roller_skating_mouse", []() { return std::make_unique<RollerSkatingMouse>(); });
    reg.RegisterEnemy("giant_mouse", []() { return std::make_unique<GiantMouse>(); });
    reg.RegisterEnemy("engineering_vehicle_mouse", []() { return std::make_unique<EngineeringVehicleMouse>(); });
    reg.RegisterEnemy("garbage_track_mouse", []() { return std::make_unique<CrusherTruckMouse>(); });
    reg.RegisterEnemy("mole", []() { return std::make_unique<MoleMouse>(); });
    reg.RegisterEnemy("glider_mouse", []() { return std::make_unique<GliderMouse>(); });
    reg.RegisterEnemy("bat_mouse", []() { return std::make_unique<BatThiefMouse>(); });
    reg.RegisterEnemy("cucumber_paper_boat_mouse", []() { return std::make_unique<CucumberPaperBoatMouse>(); });
    reg.RegisterEnemy("apple_duck_mouse", []() { return std::make_unique<AppleDuckMouse>(); });
    reg.RegisterEnemy("egg_tropical_fish_mouse", []() { return std::make_unique<EggTropicalFishMouse>(); });
    reg.RegisterEnemy("orange_prince_mouse", []() { return std::make_unique<OrangePrinceMouse>(); });
    reg.RegisterEnemy("submarine_mouse", []() { return std::make_unique<SubmarineMouse>(); });
    reg.RegisterEnemy("rowboat_mouse", []() { return std::make_unique<RowboatMouse>(); });
    reg.RegisterEnemy("water_penguin_mouse", []() { return std::make_unique<WaterPenguinMouse>(); });
    reg.RegisterEnemy("cucumber_normal_mouse", []() { return std::make_unique<CucumberNormalMouse>(); });
    reg.RegisterEnemy("apple_football_fan_mouse", []() { return std::make_unique<AppleFootballFanMouse>(); });
    reg.RegisterEnemy("egg_iron_pan_mouse", []() { return std::make_unique<EggIronPanMouse>(); });
    reg.RegisterEnemy("tangerine_skateboard_mouse", []() { return std::make_unique<TangerineSkateboardMouse>(); });
    reg.RegisterEnemy("shy_landlady_mouse", []() { return std::make_unique<ShyLandladyMouse>(); });
    reg.RegisterEnemy("zombie_with_wallnut", []() { return std::make_unique<WallnutRageZombieMouse>(); });
    reg.RegisterEnemy("caribbean_mouse", []() { return std::make_unique<CaribbeanMouse>(); });
    reg.RegisterEnemy("penguin_mouse", []() { return std::make_unique<PenguinMouse>(); });
    reg.RegisterEnemy("arson_mouse", []() { return std::make_unique<ArsonMouse>(); });
    reg.RegisterEnemy("non_mainstream_mouse", []() { return std::make_unique<DodgingDancerMouse>(); });
    reg.RegisterEnemy("flute_mouse", []() { return std::make_unique<FluteMouse>(); });
    reg.RegisterEnemy("panda_mouse", []() { return std::make_unique<PandaMouse>(); });
    reg.RegisterEnemy("can_mouse", []() { return std::make_unique<CanJumperMouse>(); });
    reg.RegisterEnemy("dragon_boat_mouse", []() { return std::make_unique<DragonBoatMouse>(); });
    reg.RegisterEnemy("flagship_mouse", []() { return std::make_unique<FlagshipMouse>(); });
    reg.RegisterEnemy("thug_submarine_mouse", []() { return std::make_unique<ThugSubmarineMouse>(); });
    reg.RegisterEnemy("kof_submarine_mouse", []() { return std::make_unique<KofSubmarineMouse>(); });
    reg.RegisterEnemy("soar_mouse", []() { return std::make_unique<SoarMouse>(); });
    reg.RegisterEnemy("jet_mouse", []() { return std::make_unique<JetMouse>(); });
    reg.RegisterEnemy("dentist_mouse", []() { return std::make_unique<DentistMouse>(); });
    reg.RegisterEnemy("sawblade_mouse", []() { return std::make_unique<SawbladeMouse>(); });
    reg.RegisterEnemy("warrior_mouse", []() { return std::make_unique<WarriorMouse>(); });
    reg.RegisterEnemy("naruto_mouse", []() { return std::make_unique<NarutoMouse>(); });
    reg.RegisterEnemy("hazelnut_cannon_mouse", []() { return std::make_unique<HazelnutCannonMouse>(); });
    reg.RegisterEnemy("landmine_vehicle_mouse", []() { return std::make_unique<LandmineVehicleMouse>(); });
    reg.RegisterEnemy("waste_flying_mouse", []() { return std::make_unique<WasteFlyingMouse>(); });
    reg.RegisterEnemy("airbrone_explosive_mouse", []() { return std::make_unique<AirbroneExplosiveMouse>(); });
    reg.RegisterEnemy("priest_mouse", []() { return std::make_unique<PriestMouse>(); });
    reg.RegisterEnemy("pope_mouse", []() { return std::make_unique<PopeMouse>(); });
    reg.RegisterEnemy("wrestler_mouse", []() { return std::make_unique<WrestlerMouse>(); });

    // 7 BOSS sub-entities (not in enemies.json)
    reg.RegisterEnemy("ice_residue_ball", []() { return std::make_unique<IceResidueBallEnemy>(); });
    reg.RegisterEnemy("pharaoh_scarab", []() { return std::make_unique<PharaohScarabEnemy>(); });
    reg.RegisterEnemy("pete_claw", []() { return std::make_unique<PeteClawEnemy>(); });
    reg.RegisterEnemy("pete_spike", []() { return std::make_unique<PeteSpikeEnemy>(); });
    reg.RegisterEnemy("messenger_mace", []() { return std::make_unique<MessengerMaceEnemy>(); });
    reg.RegisterEnemy("messenger_poop", []() { return std::make_unique<MessengerPoopEnemy>(); });
    reg.RegisterEnemy("baron_bats", []() { return std::make_unique<BaronBatsEnemy>(); });

    // 9 refined 1:1 BOSSes (#1-#9)
    reg.RegisterEnemy("ice_residue", []() { return std::make_unique<IceResidueBoss>(); });
    reg.RegisterEnemy("rumble", []() { return std::make_unique<RumbleBoss>(); });
    reg.RegisterEnemy("abyss_pharaoh", []() { return std::make_unique<AbyssPharaohBoss>(); });
    reg.RegisterEnemy("pink_paul", []() { return std::make_unique<PinkPaulBoss>(); });
    reg.RegisterEnemy("blonde_mary", []() { return std::make_unique<BlondeMaryBoss>(); });
    reg.RegisterEnemy("pete", []() { return std::make_unique<PeteBoss>(); });
    reg.RegisterEnemy("hells_messenger", []() { return std::make_unique<HellsMessengerBoss>(); });
    reg.RegisterEnemy("needle_baron", []() { return std::make_unique<NeedleBaronBoss>(); });
    reg.RegisterEnemy("fog_julie", []() { return std::make_unique<FogJulieBoss>(); });

    // Stage 4A-2: full 1:1 BOSSes #10-#18 + 10 sub-entities
    RegisterPhase4BossesA2();
}

} // namespace fvm
