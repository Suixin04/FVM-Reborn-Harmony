#include "game/core/EntityBase.h"

#include "game/core/BattleEventBus.h"
#include "game/core/BattleWorld.h"
#include "game/systems/SpriteAnimSystem.h"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <unordered_map>

// Phase 2 frozen implementation of the entity base classes, ported 1:1 from
// FVM-Reborn obj_card_parent / obj_enemy_parent / obj_bullet_parent.
// -fno-exceptions compatible (exception-free).

namespace fvm {

// Defined in BattleWorld.cpp to coordinate destructible ObstacleMapObject vs raw Blocked terrain.
bool HasLiveMapObjectAtCell(int col, int row);
// Defined in Phase4EnemiesB.cpp for ufo_mouse Skill 3 global enemy_damage_reduction.
float QueryActiveUfoDamageReduction(BattleWorld& world);

namespace {

struct EnemyRuntimeAux {
    bool currentFrozen = false;
    int climbStage = 0;
    float climbEndX = 0.0f;
    float climbBaseY = 0.0f;
    float climbTotalDist = 1.0f;
};

std::unordered_map<EntityId, int> g_seaSaltShieldTimers;
std::unordered_map<EntityId, int> g_cardWakeTimers;
std::unordered_map<EntityId, EnemyRuntimeAux> g_enemyAux;

constexpr float kFlashDecay = 10.0f;
constexpr float kHitFlash = 150.0f;
constexpr int kIceDuration = 600; // 10s chill @ 60Hz
// Horizontal half-extent used for bullet <-> enemy overlap tests.
constexpr float kBulletHitRadius = 48.0f;
constexpr float kObstacleHitRadius = 46.0f;
constexpr float kLadderClimbSpeed = 2.0f;
constexpr float kLadderClimbArcHeight = 40.0f;
constexpr float kPi = 3.14159265f;

int ClampInt(int v, int lo, int hi) {
    return v < lo ? lo : (v > hi ? hi : v);
}

bool IsBrazierCardId(const std::string& cardId) {
    return cardId == "brazier" || cardId == "brazier_taurus";
}

// Returns wake-up transition duration in unpaused 60Hz ticks for cards currently on a
// dedicated *_sleep sprite sheet (matching upstream obj_*/Step_0.gml wake_timer),
// or 0 for sleeping cards without an awake sheet (which jump straight to Idle).
int ComputeCardWakeDurationTicks(const CardBase& c) {
    if (c.spriteName.find("_sleep") == std::string::npos) {
        return 0;
    }
    const int slowMul = c.isSlowdown ? 2 : 1;
    if (c.cardId == "ice_bucket_bomb") {
        return 3 * 6 * slowMul; // 18 ticks (3 * flash_speed 6)
    }
    if (c.cardId == "kettle_bomb") {
        return 3 * 5 * slowMul; // 15 ticks (3 * flash_speed 5)
    }
    // coffee_pot, oden_pot, rotating_coffee_pot: 5 * flash_speed 5 = 25 ticks
    return 5 * 5 * slowMul;
}

// Mirrors upstream global.eat_order = ["shield", "shield_outer", "normal", "lilypad"].
// Returns 0..3 (lower = higher bite priority) or -1 if untargetable ("coffee"/Floating).
int GetCardEatOrderPriority(const BattleWorld& world, const CardBase& c) {
    if (!c.alive || c.hp <= 0.0f || c.layer == CardLayer::Floating) {
        return -1;
    }
    // Upstream obj_soda_bubble & obj_cotton_candy have plant_type = "coffee" unless on lava.
    if (c.cardId == "soda_bubble" || c.cardId == "cotton_candy") {
        const GridCell* cell = world.GetCell(c.gridCol, c.gridRow);
        if (cell != nullptr && cell->terrain == TerrainType::Lava) {
            return 3; // "lilypad"
        }
        return -1;
    }
    if (const CardDef* def = world.FindCardDef(c.cardId)) {
        const std::string& pt = def->GetShape(c.shape).plantType;
        if (pt == "coffee") {
            return -1;
        }
        if (pt == "shield") {
            return 0;
        }
        if (pt == "shield_outer") {
            return 1;
        }
        if (pt == "normal") {
            return 2;
        }
        if (pt == "lilypad") {
            return 3;
        }
    }
    if (c.layer == CardLayer::Overlay) {
        return 1;
    }
    if (c.layer == CardLayer::Main) {
        return 2;
    }
    if (c.layer == CardLayer::Base) {
        return 3;
    }
    return -1;
}

// Upstream obj_enemy_parent/Step_0.gml:82-92 & enemy Create_0.gml exclusions:
// vehicles, crushers, tunnelers/moles, kangaroos, and BOSSes never climb ladders.
bool IsNoLadderEnemyId(const std::string& id) {
    static const char* const kNoLadderIds[] = {
        "engineering_vehicle_mouse",
        "garbage_track_mouse",
        "landmine_vehicle_mouse",
        "hazelnut_cannon_mouse",
        "ice_cart_mouse",
        "snail_mouse",
        "suv_mouse",
        "trojan_horse",
        "mole",
        "dentist_mouse",
        "sawblade_mouse",
        "desert_mole",
        "sardine_mouse",
        "seal_mouse",
        "kangaroo",
        "jet_mouse",
        "soar_mouse",
    };
    for (const char* item : kNoLadderIds) {
        if (std::strcmp(id.c_str(), item) == 0) {
            return true;
        }
    }
    return false;
}

bool IsTunnelerEnemyId(const std::string& id) {
    return id == "mole" || id == "dentist_mouse" || id == "sawblade_mouse" ||
           id == "desert_mole" || id == "sardine_mouse" || id == "seal_mouse";
}

// Mirrors scripts/can_target_on/can_target_on.gml :: can_hit(bullet_target_type, enemy_target_type).
bool BulletCanHitEnemy(const BulletBase& b, const EnemyBase& e) {
    if (!e.alive || e.hp <= 0.0f || e.gridRow != b.row) {
        return false;
    }
    // Unlit ghost_mouse ("invisible") cannot be hit by ground or anti-air projectiles.
    if (e.enemyId == "ghost_mouse" && e.feature == TargetFeature::Air) {
        return false;
    }
    // Air targets ("air") require anti-air / homing / all-target projectiles.
    if (e.feature == TargetFeature::Air) {
        return b.targetType == TargetFeature::Air;
    }
    // Submerged divers ("diver") evade straight projectiles; lobbed/underwater shots hit them.
    const bool submergedDiver =
        (e.feature == TargetFeature::Underwater) ||
        (e.spriteName == "spr_diver_mouse" && e.state != EnemyState::Attack &&
         !e.isFrozen && !e.isStun);
    if (submergedDiver) {
        return b.targetType == TargetFeature::Underwater ||
               b.damageType == DamageType::Lobbed;
    }
    // Underground tunnelers ("underground") evade normal/lobbed/pierce straight bullets.
    const bool undergroundDigging =
        (e.feature == TargetFeature::Underground) ||
        (e.state == EnemyState::Dig && IsTunnelerEnemyId(e.enemyId));
    if (undergroundDigging) {
        return b.targetType == TargetFeature::Underground;
    }
    // Actively breakdancing mice ("dance") dodge non-piercing bullets unless frozen/stunned/biting (v3.2.0).
    if ((e.enemyId == "non_mainstream_mouse" || e.enemyId == "little_monster_mouse") &&
        !e.isFrozen && !e.isStun && e.state != EnemyState::Attack &&
        (e.state == EnemyState::Acting || e.spriteName.find("_dance_") != std::string::npos)) {
        return b.damageType == DamageType::Pierce;
    }
    return true;
}

bool IsCellOccupyingEnemyAt(const BattleWorld& world, int col, int row) {
    for (const auto& up : world.GetEnemies()) {
        const EnemyBase* e = up.get();
        if (e == nullptr || !e->alive || e->hp <= 0.0f) {
            continue;
        }
        if (e->gridCol == col && e->gridRow == row) {
            const std::string& id = e->enemyId;
            if (id == "pharaoh_coffin" || id == "mario_pipeline" || id == "pharaoh_bandage" ||
                id == "angelababy_diamond" || id == "beverage_skill_1_bullet" ||
                id == "ice_giant_mouse_ice_spike" || id == "ice_giant_mouse_ice_barrier" ||
                id == "snow_giant_mouse_grave") {
                return true;
            }
        }
    }
    return false;
}

void EmitEnemyUnfreezeEffect(const EnemyBase& e) {
    BattleEventBus::Instance().EmitSfx("snd_mouse_unfreeze", 0.8f);
    // Upstream obj_enemy_parent/Step_0.gml:671 spawns obj_unfreeze_effect at (x, y + 50);
    // enemies render at enemyBaseY = e.y + 34.0f, so e.y + 84.0f matches the frozen ice block 1:1.
    BattleEventBus::Instance().EmitVfx("spr_mouse_frozen", e.x, e.y + 84.0f, 1.8f, 25);
}

bool IsNonPeriodicCard(const CardBase& c) {
    if (c.attackType == AttackType::Defense ||
        c.attackType == AttackType::Bomb ||
        c.attackType == AttackType::Support) {
        return true;
    }
    static const char* const kNonPeriodicIds[] = {
        "player",
        "toast_bread",
        "chocolate_bread",
        "wooden_plate",
        "melon_shield",
        "horseshoe_crab_bread",
        "mouse_clip",
        "flour_sack",
        "coke_bomb",
        "ice_bucket_bomb",
        "kettle_bomb",
        "wine_bottle_bomb",
        "skewer_bomb",
        "aquarius_elve",
        "whisky_bomb",
        "bull_firework",
        "rabbit_lantern",
        "delicacy_firework",
        "pineapple_explosive_bread",
        "chili_powder",
        "magic_chicken",
        "hamburger",
        "steel_wool",
        "cat_box",
        "cat_chest",
        "coffee_grounds",
        "wooden_cork",
        "cotton_candy",
        "soda_bubble",
        "ice_cream",
        "sea_salt",
        "brazier",
        "brazier_taurus",
        "oil_lamp",
        "ventilation_fan",
        "cherry_pudding",
        "fruit_tart",
        "lightning_baguette",
        "firework_dragon",
    };
    for (const char* item : kNonPeriodicIds) {
        if (std::strcmp(c.cardId.c_str(), item) == 0) {
            return true;
        }
    }
    return false;
}

bool IsStealthedGhostForCard(const BattleWorld& world, const EnemyBase& e) {
    if (e.enemyId != "ghost_mouse") {
        return false;
    }
    if (e.feature != TargetFeature::Air) {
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
        } else if (IsBrazierCardId(c->cardId)) {
            if (dis == 0) {
                minDis = std::min(minDis, 1);
            } else if (dis == 1) {
                minDis = std::min(minDis, 4);
            }
        }
    }
    return minDis > 2;
}

bool IsSubmergedDiverForCard(const EnemyBase& e) {
    if (e.feature == TargetFeature::Underwater) {
        return true;
    }
    return e.spriteName == "spr_diver_mouse" && e.state != EnemyState::Attack &&
           !e.isFrozen && !e.isStun;
}

bool CanCardTargetNormal(const BattleWorld& world, const EnemyBase& e) {
    if (!e.alive || e.hp <= 0.0f) {
        return false;
    }
    if (e.feature == TargetFeature::Air ||
        e.feature == TargetFeature::Underground ||
        e.state == EnemyState::Dig) {
        return false;
    }
    if (IsSubmergedDiverForCard(e) || IsStealthedGhostForCard(world, e)) {
        return false;
    }
    return true;
}

bool CanCardTargetThrow(const BattleWorld& world, const EnemyBase& e) {
    if (!e.alive || e.hp <= 0.0f) {
        return false;
    }
    if (e.feature == TargetFeature::Air ||
        e.feature == TargetFeature::Underground ||
        e.state == EnemyState::Dig) {
        return false;
    }
    if (IsStealthedGhostForCard(world, e)) {
        return false;
    }
    return true;
}

bool CardHasValidPeriodicTarget(BattleWorld& world, const CardBase& c) {
    if (c.attackType == AttackType::Producer ||
        c.cardId == "small_fire" || c.cardId == "goblet_lamp" ||
        c.cardId == "large_fire" || c.cardId == "mini_pizza_oven" ||
        c.cardId == "dragon_fruit" || c.cardId == "durian" ||
        c.cardId == "pizza_oven" || c.cardId == "chocolate_cannon") {
        return true;
    }

    if (c.cardId == "parsnip_salad") {
        const int boostRad = (c.shape < 1) ? 1 : 2;
        for (const auto& up : world.GetCards()) {
            const CardBase* other = up.get();
            if (!other || !other->alive || other->id == c.id) {
                continue;
            }
            if (std::abs(other->gridRow - c.gridRow) <= boostRad &&
                std::abs(other->gridCol - c.gridCol) <= boostRad &&
                other->hp < other->maxHp) {
                return true;
            }
        }
        return false;
    }

    const int cols = world.GetCols();
    const std::string& cid = c.cardId;

    if (cid == "tang_hu_lu") {
        for (const auto& up : world.GetEnemies()) {
            const EnemyBase* e = up.get();
            if (e && e->alive && e->hp > 0.0f && e->y > 0.0f &&
                e->feature == TargetFeature::Air && !IsStealthedGhostForCard(world, *e)) {
                return true;
            }
        }
        return false;
    }

    if (cid == "takoyaki") {
        for (const auto& up : world.GetEnemies()) {
            const EnemyBase* e = up.get();
            if (!e || !e->alive || e->hp <= 0.0f || e->y <= 0.0f) {
                continue;
            }
            if (e->feature == TargetFeature::Underground || e->state == EnemyState::Dig ||
                IsStealthedGhostForCard(world, *e)) {
                continue;
            }
            return true;
        }
        return false;
    }

    if (cid == "curry_lobster_cannon") {
        for (const auto& up : world.GetEnemies()) {
            const EnemyBase* e = up.get();
            if (!e || !e->alive || e->hp <= 0.0f || e->y <= 0.0f) {
                continue;
            }
            if (e->gridCol < 0 || e->gridCol > cols + 1) {
                continue;
            }
            if (e->feature == TargetFeature::Underground || e->state == EnemyState::Dig ||
                IsStealthedGhostForCard(world, *e)) {
                continue;
            }
            return true;
        }
        return false;
    }

    if (cid == "salad_pult" || cid == "stinky_tofu_pult" ||
        cid == "egg_boiler_pult" || cid == "ice_egg_boiler_pult" ||
        cid == "chocolate_pult" || cid == "ice_cream_pult") {
        const float maxDist = 11.0f * kGridCellSizeX;
        for (const auto& up : world.GetEnemies()) {
            const EnemyBase* e = up.get();
            if (e && e->gridRow == c.gridRow &&
                e->x >= c.x - 20.0f && e->x <= c.x + maxDist &&
                e->gridCol <= cols + 1 && CanCardTargetThrow(world, *e)) {
                return true;
            }
        }
        return false;
    }

    if (cid == "sausage" || cid == "hotdog_cannon") {
        for (const auto& up : world.GetEnemies()) {
            const EnemyBase* e = up.get();
            if (!e || !e->alive || e->hp <= 0.0f || e->gridRow != c.gridRow) {
                continue;
            }
            if (e->x < c.x - 20.0f || e->gridCol > cols + 1) {
                continue;
            }
            if ((e->feature == TargetFeature::Air && !IsStealthedGhostForCard(world, *e)) ||
                CanCardTargetNormal(world, *e)) {
                return true;
            }
        }
        return false;
    }

    if (cid == "triple_wine_rack") {
        for (const auto& up : world.GetEnemies()) {
            const EnemyBase* e = up.get();
            if (e && std::abs(e->gridRow - c.gridRow) <= 1 &&
                e->x >= c.x - 20.0f && e->gridCol <= cols + 1 &&
                CanCardTargetNormal(world, *e)) {
                return true;
            }
        }
        return false;
    }

    if (cid == "roast_lizard_pult" || cid == "pan_fried_bun" || cid == "sugar_ball_pult") {
        const int maxCol = (cid == "pan_fried_bun") ? cols : (cols + 1);
        for (const auto& up : world.GetEnemies()) {
            const EnemyBase* e = up.get();
            if (e && std::abs(e->gridRow - c.gridRow) <= 1 &&
                e->gridCol >= c.gridCol && e->gridCol <= maxCol &&
                CanCardTargetThrow(world, *e)) {
                return true;
            }
        }
        return false;
    }

    if (cid == "coffee_cup" || cid == "water_tea_cup" || cid == "coffee_pot") {
        const int span = (cid == "coffee_pot") ? 4 : 3;
        const int maxCol = (c.shape >= 2) ? (cols + 1) : (c.gridCol + span);
        for (const auto& up : world.GetEnemies()) {
            const EnemyBase* e = up.get();
            if (!e || e->gridRow != c.gridRow || !CanCardTargetNormal(world, *e)) {
                continue;
            }
            const GridCoord ec = world.WorldToGrid(e->x, e->y);
            if (ec.col >= c.gridCol && ec.col <= maxCol) {
                return true;
            }
        }
        return false;
    }

    if (cid == "oden_pot") {
        for (const auto& up : world.GetEnemies()) {
            const EnemyBase* e = up.get();
            if (!e || !CanCardTargetNormal(world, *e)) {
                continue;
            }
            const GridCoord ec = world.WorldToGrid(e->x, e->y);
            if (c.shape < 2) {
                if (e->gridRow == c.gridRow && ec.col >= c.gridCol && ec.col <= c.gridCol + 4) {
                    return true;
                }
            } else {
                if (std::abs(e->gridRow - c.gridRow) <= 1 && std::abs(ec.col - c.gridCol) <= 2) {
                    return true;
                }
            }
        }
        return false;
    }

    if (cid == "rotating_coffee_pot") {
        const float radius = (c.shape >= 2) ? 350.0f : 220.0f;
        const int rowSpan = (c.shape >= 2) ? 2 : 1;
        for (const auto& up : world.GetEnemies()) {
            const EnemyBase* e = up.get();
            if (!e || !CanCardTargetNormal(world, *e)) {
                continue;
            }
            if (std::abs(e->gridRow - c.gridRow) <= rowSpan &&
                std::hypot(e->x - c.x, e->y - c.y) <= radius) {
                return true;
            }
        }
        return false;
    }

    if (cid == "tar_sprayer") {
        const float reach = static_cast<float>((c.shape >= 1) ? 7 : 5) * kGridCellSizeX;
        for (const auto& up : world.GetEnemies()) {
            const EnemyBase* e = up.get();
            if (e && e->gridRow == c.gridRow &&
                e->x >= c.x - 20.0f && e->x <= c.x + reach &&
                CanCardTargetNormal(world, *e)) {
                return true;
            }
        }
        return false;
    }

    if (cid == "beef_hotpot") {
        const float reach = ((c.shape >= 1) ? 5.5f : 4.5f) * kGridCellSizeX;
        for (const auto& up : world.GetEnemies()) {
            const EnemyBase* e = up.get();
            if (e && e->gridRow == c.gridRow &&
                e->x >= c.x - 20.0f && e->x <= c.x + reach &&
                CanCardTargetNormal(world, *e)) {
                return true;
            }
        }
        return false;
    }

    if (cid == "spicy_pot") {
        const int maxCols = (c.shape >= 1) ? 5 : 4;
        for (const auto& up : world.GetEnemies()) {
            const EnemyBase* e = up.get();
            if (e && std::abs(e->gridRow - c.gridRow) <= 1 &&
                e->gridCol >= c.gridCol && e->gridCol <= c.gridCol + maxCols &&
                CanCardTargetNormal(world, *e)) {
                return true;
            }
        }
        return false;
    }

    if (cid == "xinjiang_fried_noodles") {
        const float reach = ((c.shape >= 2) ? 4.5f : 3.5f) * kGridCellSizeX + 20.0f;
        for (const auto& up : world.GetEnemies()) {
            const EnemyBase* e = up.get();
            if (e && e->gridRow == c.gridRow &&
                std::fabs(e->x - c.x) <= reach &&
                CanCardTargetNormal(world, *e)) {
                return true;
            }
        }
        return false;
    }

    if (cid == "fishbone" || cid == "iron_fishbone" || cid == "sugar_roxburghii") {
        for (const auto& up : world.GetEnemies()) {
            const EnemyBase* e = up.get();
            if (e && e->gridRow == c.gridRow &&
                std::fabs(e->x - c.x) <= 80.0f &&
                CanCardTargetNormal(world, *e)) {
                return true;
            }
        }
        return false;
    }

    if (cid == "double_water_pipe") {
        for (const auto& up : world.GetEnemies()) {
            const EnemyBase* e = up.get();
            if (e && e->gridRow == c.gridRow && e->gridCol <= cols + 1 &&
                CanCardTargetNormal(world, *e)) {
                return true;
            }
        }
        return false;
    }

    if (cid == "triple_long_bao" || cid == "triple_ice_long_bao" ||
        cid == "king_triple_long_bao") {
        for (const auto& up : world.GetEnemies()) {
            const EnemyBase* e = up.get();
            if (!e || !CanCardTargetNormal(world, *e)) {
                continue;
            }
            if ((e->gridRow == c.gridRow && e->x >= c.x - 20.0f && e->gridCol <= cols + 1) ||
                (e->gridRow != c.gridRow && e->gridCol == c.gridCol)) {
                return true;
            }
        }
        return false;
    }

    if (cid == "coal_starfish") {
        for (const auto& up : world.GetEnemies()) {
            const EnemyBase* e = up.get();
            if (e && (e->gridRow == c.gridRow || e->gridCol == c.gridCol) &&
                e->gridCol <= cols + 1 && CanCardTargetNormal(world, *e)) {
                return true;
            }
        }
        return false;
    }

    if (cid == "cactus_sashimi") {
        for (const auto& up : world.GetEnemies()) {
            const EnemyBase* e = up.get();
            if (!e || e->gridCol > cols + 1 || !CanCardTargetNormal(world, *e)) {
                continue;
            }
            if ((std::abs(e->gridRow - c.gridRow) <= 1 && e->gridCol >= c.gridCol) ||
                e->gridRow == c.gridRow) {
                return true;
            }
        }
        return false;
    }

    if (cid == "nut_frier") {
        for (const auto& up : world.GetEnemies()) {
            const EnemyBase* e = up.get();
            if (e && e->gridCol >= c.gridCol && e->gridCol <= cols + 1 &&
                CanCardTargetNormal(world, *e)) {
                return true;
            }
        }
        return false;
    }

    // Default single-lane straight shooter check (xiao_long_bao, double_long_bao,
    // ice_long_bao, double_ice_long_bao, gatlin_long_bao, gatlin_ice_long_bao,
    // king_long_bao, and custom/demo Shooter cards).
    const float maxRange = (c.range > 50.0f) ? std::max(c.range, 11.0f * kGridCellSizeX)
                                             : (11.0f * kGridCellSizeX);
    for (const auto& up : world.GetEnemies()) {
        const EnemyBase* e = up.get();
        if (e && e->gridRow == c.gridRow &&
            e->x >= c.x - 20.0f && e->x <= c.x + maxRange &&
            e->gridCol <= cols + 1 && CanCardTargetNormal(world, *e)) {
            return true;
        }
    }
    return false;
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
    g_cardWakeTimers.clear();
    g_enemyAux.clear();
}

void SyncEnemyUnfreezeAfterStep(EnemyBase& e, bool wasFrozenBefore) {
    auto it = g_enemyAux.find(e.id);
    if (!e.alive || e.hp <= 0.0f) {
        if (it != g_enemyAux.end()) {
            g_enemyAux.erase(it);
        }
        return;
    }
    if (e.isFrozen || e.frozenTimer > 0) {
        g_enemyAux[e.id].currentFrozen = true;
        return;
    }
    const bool hadFrozen = (it != g_enemyAux.end() && it->second.currentFrozen) || wasFrozenBefore;
    // If EnemyBase::OnStep already handled the unfreeze on this tick, currentFrozen is already false;
    // wasFrozenBefore only triggers fallback for custom OnStep subclasses that never touched g_enemyAux.
    if (it != g_enemyAux.end()) {
        if (it->second.currentFrozen) {
            it->second.currentFrozen = false;
            EmitEnemyUnfreezeEffect(e);
        }
    } else if (hadFrozen) {
        EmitEnemyUnfreezeEffect(e);
    }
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
            const int wakeTicks = ComputeCardWakeDurationTicks(*this);
            if (wakeTicks > 0) {
                state = CardState::Awake;
                g_cardWakeTimers[id] = wakeTicks;
            } else {
                state = CardState::Idle;
            }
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
    if (state == CardState::Awake) {
        auto wit = g_cardWakeTimers.find(id);
        if (wit == g_cardWakeTimers.end() || --wit->second <= 0) {
            if (wit != g_cardWakeTimers.end()) {
                g_cardWakeTimers.erase(wit);
            }
            state = CardState::Idle;
        } else {
            return;
        }
    }

    // Chill doubles the production / attack period.
    cycle = isSlowdown ? originCycle * 2 : originCycle;
    if (cycle <= 0 || IsNonPeriodicCard(*this)) {
        return;
    }
    if (state == CardState::Grow || state == CardState::Ready) {
        return;
    }

    // Upstream obj_xiao_long_bao/Step_0.gml:14-29 & obj_small_fire/Step_0.gml:12-39:
    // Shooter / lobber cards reset attackTimer = 0 and stay Idle when no target is present;
    // when a target exists, enter CardState::Attack during (cycle - windup, cycle) to play
    // the full windup animation BEFORE firing on tick cycle, then immediately return to Idle.
    if (!CardHasValidPeriodicTarget(world, *this)) {
        attackTimer = 0;
        if (state == CardState::Attack) {
            state = CardState::Idle;
        }
        return;
    }

    const int rawWindup = SpriteAnimSystem::GetCardAttackWindupTicks(*this);
    const int windupTicks = ClampInt(rawWindup, 0, std::max(0, cycle - 1));
    const int windupStart = cycle - windupTicks;

    ++attackTimer;
    if (attackTimer < cycle) {
        if (windupTicks > 0 && attackTimer >= windupStart) {
            state = CardState::Attack;
        }
        return;
    }

    attackTimer = 0;
    state = CardState::Idle;
    OnAttack(world);
    if (alive && state == CardState::Attack) {
        state = CardState::Idle;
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
    if (id != kInvalidEntityId) {
        g_enemyAux.erase(id);
    }
}

void EnemyBase::OnStep(BattleWorld& world) {
    if (world.IsPaused()) {
        return;
    }

    EnemyRuntimeAux& aux = g_enemyAux[id];
    const float logicalRowY = (aux.climbStage == 1) ? aux.climbBaseY : y;

    // Track grid cell from world position (may be off-board to the right).
    const GridCoord gc = world.WorldToGrid(x, logicalRowY);
    gridCol = gc.col;
    gridRow = gc.row;

    if (iceTimer > 0) {
        --iceTimer;
        isSlowdown = true;
    } else {
        isSlowdown = false;
    }
    if (isFrozen) {
        aux.currentFrozen = true;
    }
    if (frozenTimer > 0) {
        aux.currentFrozen = true;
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
        if (aux.climbStage == 1) {
            y = aux.climbBaseY;
        }
        g_enemyAux.erase(id);
        frozenTimer = 0;
        isFrozen = false;
        scareTimer = 0;
        stunTimer = 0;
        state = EnemyState::Dead;
        targetCardId = kInvalidEntityId;
        return;
    }

    // Upstream obj_enemy_parent/Step_0.gml:580-586: shatter ice block & play SFX on thaw.
    if (aux.currentFrozen && !isFrozen) {
        aux.currentFrozen = false;
        EmitEnemyUnfreezeEffect(*this);
    }

    const float currentMoveSpeed = isSlowdown ? moveSpeed * 0.5f : moveSpeed;
    const int currentAtkCycle = isSlowdown ? atkCycle * 2 : atkCycle;

    if (isFrozen || isScare || isStun) {
        return;
    }

    ++timer;

    // Upstream obj_enemy_parent/Step_0.gml:97-190: ordinary ground mice climb ladders
    // (`GridCell::hasLadder`) along an in-lane sine arc and land to the left of the plant.
    const bool ladderEligible = canUseLadder && !isBoss && moveSpeed > 0.0f &&
                                feature == TargetFeature::Land && !IsNoLadderEnemyId(enemyId);
    if (aux.climbStage == 0 &&
        (state == EnemyState::Normal || state == EnemyState::Attack) &&
        ladderEligible && gridRow >= 0 && gridRow < world.GetRows()) {
        auto tryStartLadderClimbAtCol = [&](int checkCol) -> bool {
            if (!world.IsInsideGrid(checkCol, gridRow)) {
                return false;
            }
            const GridCell* cell = world.GetCell(checkCol, gridRow);
            if (cell == nullptr || !cell->hasLadder) {
                return false;
            }
            CardBase* ladderPlant = nullptr;
            for (int l = static_cast<int>(CardLayer::Overlay); l >= 0; --l) {
                const EntityId cid = cell->cardLayers[static_cast<size_t>(l)];
                if (cid == kInvalidEntityId) {
                    continue;
                }
                CardBase* c = world.FindCard(cid);
                if (c != nullptr && c->alive && c->hp > 0.0f && c->layer != CardLayer::Floating) {
                    ladderPlant = c;
                    break;
                }
            }
            if (ladderPlant == nullptr) {
                return false;
            }
            const float dx = x - ladderPlant->x;
            if (dx > -kGridCellSizeX * 0.25f && dx <= attackRange) {
                aux.climbEndX = ladderPlant->x - kGridCellSizeX * 0.5f - 2.0f;
                aux.climbBaseY = y;
                aux.climbTotalDist = std::max(1.0f, std::fabs(aux.climbEndX - x));
                aux.climbStage = 1;
                targetCardId = kInvalidEntityId;
                attackTimer = 0;
                state = EnemyState::Idle;
                return true;
            }
            return false;
        };

        if (!tryStartLadderClimbAtCol(gridCol)) {
            tryStartLadderClimbAtCol(gridCol - 1);
        }
    }

    if (aux.climbStage == 1) {
        const float dx = aux.climbEndX - x;
        if (std::fabs(dx) <= kLadderClimbSpeed) {
            x = aux.climbEndX;
            y = aux.climbBaseY;
            aux.climbStage = 0;
            state = EnemyState::Normal;
            timer = 0;
            const GridCoord landedGc = world.WorldToGrid(x, y);
            gridCol = landedGc.col;
            gridRow = landedGc.row;
        } else {
            x += (dx < 0.0f ? -1.0f : 1.0f) * kLadderClimbSpeed;
            float t = 1.0f - (std::fabs(aux.climbEndX - x) / aux.climbTotalDist);
            t = std::clamp(t, 0.0f, 1.0f);
            y = aux.climbBaseY - std::sin(t * kPi) * kLadderClimbArcHeight;
            const GridCoord climbGc = world.WorldToGrid(x, aux.climbBaseY);
            gridCol = climbGc.col;
            gridRow = climbGc.row;
            return;
        }
    }

    // Find the highest-priority card ahead within biting range on the same row,
    // strictly following global.eat_order = ["shield", "shield_outer", "normal", "lilypad"].
    const bool reverseDir = (attackRange < 0.0f) || (moveSpeed < 0.0f);
    const float reach = std::fabs(attackRange);
    auto findTarget = [&]() -> CardBase* {
        CardBase* best = nullptr;
        int bestPrio = 999;
        for (const auto& c : world.GetCards()) {
            if (!c || !c->alive || c->hp <= 0.0f) {
                continue;
            }
            if (c->gridRow != gridRow) {
                continue;
            }
            // Ordinary mice walk over dwarf traps; only giant enemies attack them.
            if (!giantType && c->shapeFeature == "dwarf") {
                continue;
            }
            const int prio = GetCardEatOrderPriority(world, *c);
            if (prio < 0) {
                continue;
            }
            const float dx = reverseDir ? (c->x - x) : (x - c->x);
            if (dx > 0.0f && dx <= reach) {
                if (best == nullptr) {
                    best = c.get();
                    bestPrio = prio;
                } else {
                    const bool sameCell = (c->gridCol == best->gridCol) ||
                                          (std::fabs(c->x - best->x) <= 1.0f);
                    const bool closerFront = reverseDir ? (c->x < best->x) : (c->x > best->x);
                    if ((!sameCell && closerFront) || (sameCell && prio < bestPrio)) {
                        best = c.get();
                        bestPrio = prio;
                    }
                }
            }
        }
        return best;
    };

    if (state == EnemyState::Normal) {
        x -= currentMoveSpeed * moveSpeedModify;
        const GridCoord movedGc = world.WorldToGrid(x, y);
        gridCol = movedGc.col;
        gridRow = movedGc.row;
        CardBase* target = findTarget();
        if (target != nullptr) {
            state = EnemyState::Attack;
            targetCardId = target->id;
            attackTimer = 0;
            timer = 0;
        }
    } else if (state == EnemyState::Attack) {
        // Re-evaluate eat_order every frame so newly placed Overlay shields immediately
        // intercept bites before the Main plant underneath!
        CardBase* target = findTarget();
        if (target == nullptr) {
            state = EnemyState::Normal;
            targetCardId = kInvalidEntityId;
            attackTimer = 0;
            timer = 0;
            return;
        }
        targetCardId = target->id;
        ++attackTimer;
        if (attackTimer >= currentAtkCycle) {
            attackTimer = 0;
            if (!target->invincible) {
                target->OnDamaged(world, atk);
            }
        }
    }
}

float EnemyBase::OnTakeDamage(BattleWorld& world, float amount, DamageType type) {
    if (!alive || hp <= 0.0f || amount <= 0.0f) {
        return 0.0f;
    }
    if (!isBoss) {
        const float red = QueryActiveUfoDamageReduction(world);
        if (red > 0.0f) {
            amount *= (1.0f - red);
        }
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
            if (isFrozen || frozenTimer > 0) {
                g_enemyAux[id].currentFrozen = true;
            }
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

    // 1. Brazier ignition & Cherry Pudding bounce (obj_bullet_parent/Collision_obj_brazier & cherry_pudding).
    const int clampedBulletRow =
        (world.GetRows() > 0) ? ClampInt(row, 0, world.GetRows() - 1) : 0;
    const float laneCenterY =
        (world.GetRows() > 0) ? world.GridToWorld(0, clampedBulletRow).y : y;
    if ((collidesBrazier && burnt < maxBurn) || (collidesBounce && !bounced)) {
        const GridCoord gc = world.WorldToGrid(x, laneCenterY);
        if (gc.valid) {
            for (const auto& up : world.GetCards()) {
                const CardBase* c = up.get();
                if (!c || !c->alive || c->hp <= 0.0f || c->gridRow != row || c->gridCol != gc.col) {
                    continue;
                }
                if (collidesBrazier && burnt < maxBurn && IsBrazierCardId(c->cardId) &&
                    brazierVisited.count(c->id) == 0) {
                    brazierVisited.insert(c->id);
                    ++burnt;
                    const float mult = (c->atk > 0.0f) ? c->atk : 2.0f;
                    if (burnDamageLevel >= 2 && burnt < burnDamageLevel) {
                        damageType = DamageType::Normal;
                        spriteName = "spr_xiaolongbao_bullet";
                    } else if (burnt >= burnDamageLevel) {
                        damage *= mult;
                        damageType = DamageType::Fire;
                        spriteName = "spr_fire_bullet";
                    }
                    BattleEventBus::Instance().EmitSfx("snd_bullet_burnt", 0.65f);
                } else if (collidesBounce && !bounced && c->cardId == "cherry_pudding") {
                    vx = -vx;
                    damage += (c->atk > 0.0f) ? c->atk : ((c->shape >= 2) ? 4.0f : 3.0f);
                    bounced = true;
                }
            }
        }
    }

    // 2. Fruit Tart damage aura (obj_bullet_parent :: bullet_apply_atk_bonus):
    //    shape 0 = same row & x <= tart.x; shape 1 = entire same row; shape >= 2 = 3 adjacent rows.
    //    Multiple overlapping tarts apply ONLY the single highest card atk (no cumulative multiply).
    if (usesAtkBonus && !atkModified) {
        float bestBonus = -1.0f;
        for (const auto& up : world.GetCards()) {
            const CardBase* c = up.get();
            if (!c || !c->alive || c->hp <= 0.0f || c->cardId != "fruit_tart") {
                continue;
            }
            const bool covers =
                (c->gridRow == row && ((c->shape <= 0 && c->x >= x) || c->shape == 1)) ||
                (std::abs(c->gridRow - row) <= 1 && c->shape >= 2);
            if (covers && c->atk > bestBonus) {
                bestBonus = c->atk;
            }
        }
        if (bestBonus > 0.0f) {
            damage *= bestBonus;
            atkModified = true;
        }
    }

    // 3. Obstacle blocking (obj_bullet_parent/Collision_obj_obstacle: only "normal"/Land bullets).
    if (collidesObstacle && targetType == TargetFeature::Land) {
        const GridCoord gc = world.WorldToGrid(x, laneCenterY);
        if (gc.valid && row >= 0 && row < world.GetRows()) {
            const GridCell* cell = world.GetCell(gc.col, row);
            if (cell != nullptr && cell->terrain == TerrainType::Blocked &&
                !IsCellOccupyingEnemyAt(world, gc.col, row)) {
                const WorldPos cellCenter = world.GridToWorld(gc.col, row);
                if (std::fabs(x - cellCenter.x) <= kObstacleHitRadius) {
                    // Defer destruction by one loop step if a destructible ObstacleMapObject
                    // in BattleWorld::StepEntities() will absorb bullet damage on this tick.
                    if (!HasLiveMapObjectAtCell(gc.col, row)) {
                        alive = false;
                    }
                    return;
                }
            }
        }
    }

    // 4. Enemy collision with full can_hit target feature filtering.
    if (collidesEnemy) {
        EnemyBase* hit = nullptr;
        for (const auto& e : world.GetEnemies()) {
            if (!e || !BulletCanHitEnemy(*this, *e)) {
                continue;
            }
            if (std::fabs(x - e->x) <= kBulletHitRadius) {
                // Frontmost overlapping enemy along flight direction is struck first.
                if (hit == nullptr || (vx < 0.0f ? (e->x > hit->x) : (e->x < hit->x))) {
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
    return x > 2200.0f || y > 1200.0f || x < -200.0f || y < -200.0f;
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