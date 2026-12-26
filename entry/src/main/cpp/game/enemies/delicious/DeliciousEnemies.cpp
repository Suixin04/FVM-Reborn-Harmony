#include "game/enemies/delicious/DeliciousEnemies.h"
#include "game/core/BattleEventBus.h"
#include "game/core/BattleWorld.h"
#include "game/core/BehaviorRegistry.h"
#include "game/systems/SpriteAnimSystem.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <string>
#include <vector>

namespace fvm {

namespace {

bool IsBlockingBreadId(const std::string& cardId) {
    return cardId == "chocolate_bread" || cardId == "pineapple_explosive_bread";
}

bool IsWaterRow(BattleWorld& world, int row) {
    if (row < 0 || row >= world.GetRows()) {
        return false;
    }
    const GridCell* cell = world.GetCell(0, row);
    if (cell != nullptr && cell->terrain == TerrainType::Water) {
        return true;
    }
    const int cols = world.GetCols();
    for (int c = 1; c < cols; ++c) {
        const GridCell* rowCell = world.GetCell(c, row);
        if (rowCell != nullptr && rowCell->terrain == TerrainType::Water) {
            return true;
        }
    }
    return false;
}

// Mirrors upstream `cell_has_block_card`: inspects every live card layer in the
// target cell so an overlay (e.g. melon_shield) cannot hide a tall blocking bread.
bool CellHasBlockCard(BattleWorld& world, int col, int row) {
    const GridCell* cell = world.GetCell(col, row);
    if (cell == nullptr) {
        return false;
    }
    for (int layerIdx = 0; layerIdx < 4; ++layerIdx) {
        const EntityId cid = cell->cardLayers[static_cast<size_t>(layerIdx)];
        if (cid == kInvalidEntityId) {
            continue;
        }
        const CardBase* c = world.FindCard(cid);
        if (c != nullptr && c->alive && c->hp > 0.0f && IsBlockingBreadId(c->cardId)) {
            return true;
        }
    }
    return false;
}

int ClampInt(int v, int lo, int hi) {
    if (hi < lo) {
        return lo;
    }
    return v < lo ? lo : (v > hi ? hi : v);
}

// ---------------------------------------------------------------------------
// 1. Skateboard Mouse: rides at 0.90 speed, vaults one non-blocking card via
//    full 11-frame spr_skateboard_mouse_skate Acting animation (66 ticks normal,
//    132 slowed, 1.8 px/tick), then switches to spr_skateboard_mouse at 0.30.
//    Blocking chocolate_bread / pineapple_explosive_bread stops the vault and
//    is chewed normally (obj_skip_mouse_parent).
// ---------------------------------------------------------------------------
class SkateboardMouse final : public EnemyBase {
public:
    SkateboardMouse() {
        hp = 170.0f;
        maxHp = 170.0f;
        moveSpeed = 0.90f;
        atk = 10.0f;
        atkCycle = 36;
        attackRange = 90.0f;
        ashProof = false;
        feature = TargetFeature::Land;
        spriteName = "spr_skateboard_mouse_skate";
    }

    void OnCreate(BattleWorld& world) override {
        EnemyBase::OnCreate(world);
        skipped_ = false;
        jumpActive_ = false;
        jumpTimer_ = 0;
        moveSpeed = 0.90f;
        spriteName = "spr_skateboard_mouse_skate";
        feature = TargetFeature::Land;
        state = EnemyState::Normal;
    }

    void OnStep(BattleWorld& world) override {
        if (!alive || world.IsPaused()) {
            return;
        }
        if (skipped_ || hp <= 0.0f) {
            spriteName = "spr_skateboard_mouse";
            moveSpeed = 0.30f;
        }
        EnemyBase::OnStep(world);
        if (!alive || hp <= 0.0f) {
            return;
        }
        if (isFrozen || isStun || isScare) {
            return;
        }

        if (!skipped_ && state == EnemyState::Attack) {
            CardBase* target = world.FindCard(targetCardId);
            bool blocked = true;
            if (target != nullptr) {
                blocked = IsBlockingBreadId(target->cardId) ||
                          CellHasBlockCard(world, target->gridCol, target->gridRow);
            }
            if (!blocked) {
                state = EnemyState::Acting;
                jumpActive_ = true;
                jumpTimer_ = 0;
                timer = 0;
                attackTimer = 0;
                targetCardId = kInvalidEntityId;
                BattleEventBus::Instance().EmitSfx("snd_card_lift", 0.65f);
            }
        }

        if (jumpActive_) {
            if (state != EnemyState::Acting) {
                jumpActive_ = false;
            } else {
                ++jumpTimer_;
                const float step = 1.8f * (isSlowdown ? 0.5f : 1.0f);
                x = std::max(kGridOffsetX - 45.0f, x - step);
                const int jumpDur = 11 * (isSlowdown ? 12 : 6);
                if (jumpTimer_ >= jumpDur) {
                    skipped_ = true;
                    jumpActive_ = false;
                    jumpTimer_ = 0;
                    moveSpeed = 0.30f;
                    attackTimer = 0;
                    timer = 0;
                    state = EnemyState::Normal;
                    spriteName = "spr_skateboard_mouse";
                }
                const GridCoord gc = world.WorldToGrid(x, y);
                if (gc.valid) {
                    gridCol = gc.col;
                    gridRow = gc.row;
                }
            }
        }
    }

private:
    bool skipped_ = false;
    bool jumpActive_ = false;
    int jumpTimer_ = 0;
};

// ---------------------------------------------------------------------------
// 2. Frog Prince Mouse: enters water with spr_frog_prince_mouse_enter (10*fs),
//    swims as spr_frog_prince_mouse_frog at 2.25 speed; upon encountering a
//    card, plays 10-frame frog-leap Acting animation (2.5 px/tick if unblocked,
//    0 px/tick in-place hop if blocked by tall bread) before transforming into
//    spr_frog_prince_mouse at 0.30 speed.
// ---------------------------------------------------------------------------
class FrogPrinceMouse final : public EnemyBase {
public:
    FrogPrinceMouse() {
        hp = 170.0f;
        maxHp = 170.0f;
        moveSpeed = 2.25f;
        atk = 10.0f;
        atkCycle = 36;
        attackRange = 90.0f;
        ashProof = false;
        specialAsh = true;
        feature = TargetFeature::Water;
        spriteName = "spr_frog_prince_mouse_enter";
    }

    void OnCreate(BattleWorld& world) override {
        EnemyBase::OnCreate(world);
        phase_ = 0;
        phaseTimer_ = 0;
        leapTimer_ = 0;
        leapBlocked_ = false;
        moveSpeed = 2.25f;
        spriteName = "spr_frog_prince_mouse_enter";
        feature = TargetFeature::Water;
        specialAsh = true;
    }

    void OnStep(BattleWorld& world) override {
        if (!alive || world.IsPaused()) {
            return;
        }
        if (phase_ == 0) {
            // Entering water animation (10 * fs ticks, moving during last 6 * fs).
            state = EnemyState::Acting;
            EnemyBase::OnStep(world);
            if (hp <= 0.0f) {
                phase_ = 3;
                moveSpeed = 0.30f;
                spriteName = "spr_frog_prince_mouse";
                state = EnemyState::Dead;
                return;
            }
            if (isFrozen || isStun || isScare) {
                return;
            }
            ++phaseTimer_;
            const int enterMoveStart = isSlowdown ? 48 : 24;
            const int enterFinishTicks = isSlowdown ? 120 : 60;
            if (phaseTimer_ >= enterMoveStart) {
                x -= isSlowdown ? 1.1f : 2.25f;
            }
            if (phaseTimer_ >= enterFinishTicks) {
                phase_ = 1;
                state = EnemyState::Normal;
                timer = 0;
                moveSpeed = 2.25f;
                spriteName = "spr_frog_prince_mouse_frog";
                BattleEventBus::Instance().EmitSfx("snd_enter_water", 0.85f);
            }
            return;
        }
        if (phase_ == 1) {
            spriteName = "spr_frog_prince_mouse_frog";
            EnemyBase::OnStep(world);
            if (!alive || hp <= 0.0f) {
                if (hp <= 0.0f) {
                    spriteName = "spr_frog_prince_mouse";
                }
                return;
            }
            if (!isFrozen && !isStun && !isScare && state == EnemyState::Attack) {
                CardBase* target = world.FindCard(targetCardId);
                leapBlocked_ = (target != nullptr) &&
                               (IsBlockingBreadId(target->cardId) ||
                                CellHasBlockCard(world, target->gridCol, target->gridRow));
                phase_ = 2;
                leapTimer_ = 0;
                timer = 0;
                attackTimer = 0;
                targetCardId = kInvalidEntityId;
                state = EnemyState::Acting;
                spriteName = "spr_frog_prince_mouse_frog";
            }
            return;
        }
        if (phase_ == 2) {
            // 10-frame frog leap (frames 8..17 of spr_frog_prince_mouse_frog via Acting)
            state = EnemyState::Acting;
            spriteName = "spr_frog_prince_mouse_frog";
            EnemyBase::OnStep(world);
            if (hp <= 0.0f) {
                phase_ = 3;
                moveSpeed = 0.30f;
                spriteName = "spr_frog_prince_mouse";
                state = EnemyState::Dead;
                return;
            }
            if (isFrozen || isStun || isScare) {
                return;
            }
            ++leapTimer_;
            if (!leapBlocked_) {
                const float step = isSlowdown ? 1.25f : 2.5f;
                x = std::max(kGridOffsetX - 45.0f, x - step);
            }
            const GridCoord gc = world.WorldToGrid(x, y);
            if (gc.valid) {
                gridCol = gc.col;
                gridRow = gc.row;
            }
            if (leapTimer_ >= 10 * (isSlowdown ? 12 : 6)) {
                phase_ = 3;
                leapTimer_ = 0;
                timer = 0;
                attackTimer = 0;
                moveSpeed = 0.30f;
                state = EnemyState::Normal;
                spriteName = (gridCol < 0) ? "spr_frog_prince_mouse_land" : "spr_frog_prince_mouse";
                BattleEventBus::Instance().EmitSfx("snd_enter_water", 0.65f);
            }
            return;
        }
        EnemyBase::OnStep(world);
        if (phase_ == 3) {
            spriteName = (gridCol < 0) ? "spr_frog_prince_mouse_land" : "spr_frog_prince_mouse";
        }
    }

private:
    int phase_ = 0; // 0=enter water, 1=frog swim, 2=frog leap, 3=prince walk
    int phaseTimer_ = 0;
    int leapTimer_ = 0;
    bool leapBlocked_ = false;
};

// ---------------------------------------------------------------------------
// 3. Kangaroo: cannot use ladders; periodically charges and leaps over
//    non-blocking cards. Blocked by chocolate_bread / pineapple_explosive_bread.
// ---------------------------------------------------------------------------
class KangarooEnemy final : public EnemyBase {
public:
    KangarooEnemy() {
        hp = 280.0f;
        maxHp = 280.0f;
        moveSpeed = 0.90f;
        atk = 10.0f;
        atkCycle = 36;
        attackRange = 90.0f;
        ashProof = false;
        feature = TargetFeature::Land;
        spriteName = "spr_kangaroo";
        canUseLadder = false;
    }

    void OnCreate(BattleWorld& world) override {
        EnemyBase::OnCreate(world);
        canUseLadder = false;
        moveSpeed = 0.90f;
        spriteName = "spr_kangaroo";
        feature = TargetFeature::Land;
        acting_ = false;
        actingTimer_ = 0;
        leapBlocked_ = false;
    }

    void OnStep(BattleWorld& world) override {
        if (!alive || world.IsPaused()) {
            return;
        }
        canUseLadder = false;

        if (acting_) {
            state = EnemyState::Acting;
            EnemyBase::OnStep(world);
            if (hp <= 0.0f) {
                acting_ = false;
                state = EnemyState::Dead;
                return;
            }
            if (isFrozen || isStun || isScare) {
                return;
            }
            ++actingTimer_;
            const int fs = isSlowdown ? 12 : 6;
            if (!leapBlocked_ && actingTimer_ >= 9 * fs && actingTimer_ <= 16 * fs) {
                x -= isSlowdown ? 1.25f : 2.5f;
            }
            if (actingTimer_ >= 16 * fs) {
                acting_ = false;
                actingTimer_ = 0;
                state = EnemyState::Normal;
                spriteName = "spr_kangaroo";
                timer = 0;
            }
            return;
        }

        if (state == EnemyState::Attack) {
            CardBase* target = world.FindCard(targetCardId);
            const bool blocking = (target != nullptr &&
                                   (IsBlockingBreadId(target->cardId) ||
                                    CellHasBlockCard(world, target->gridCol, target->gridRow)));
            if (!blocking) {
                acting_ = true;
                actingTimer_ = 0;
                leapBlocked_ = false;
                state = EnemyState::Acting;
                spriteName = "spr_kangaroo";
                EnemyBase::OnStep(world);
                if (hp <= 0.0f) {
                    acting_ = false;
                    state = EnemyState::Dead;
                }
                return;
            }
            // Blocking bread: let the base class attack/eat it.
        }

        spriteName = "spr_kangaroo";
        EnemyBase::OnStep(world);
    }

private:
    bool acting_ = false;
    int actingTimer_ = 0;
    bool leapBlocked_ = false;
};

// ---------------------------------------------------------------------------
// 4. Zombie With Flower Pot: shield form (0.36 speed, atkCycle 36) ->
//    drop transition spr_zombie_with_flower_pot_drop -> enraged form
//    spr_zombie_with_flower_pot (0.90 speed, atkCycle 18, atk unchanged).
// ---------------------------------------------------------------------------
class FlowerPotZombieMouse final : public EnemyBase {
public:
    FlowerPotZombieMouse() {
        hp = 100.0f;
        maxHp = 100.0f;
        shieldHp = 80.0f;
        shieldMaxHp = 80.0f;
        moveSpeed = 0.36f;
        atk = 10.0f;
        atkCycle = 36;
        attackRange = 90.0f;
        ashProof = false;
        feature = TargetFeature::Land;
        spriteName = "spr_zombie_with_flower_pot_shield";
    }

    void OnCreate(BattleWorld& world) override {
        EnemyBase::OnCreate(world);
        dropped_ = false;
        dropTimer_ = 0;
        feature = TargetFeature::Land;
        if (shieldHp > 0.0f) {
            spriteName = "spr_zombie_with_flower_pot_shield";
            moveSpeed = 0.36f;
            atkCycle = 36;
        } else if (hp > 0.0f) {
            StartDrop();
        }
    }

    float OnTakeDamage(BattleWorld& world, float amount, DamageType type) override {
        const float beforeShield = shieldHp;
        const float dealt = EnemyBase::OnTakeDamage(world, amount, type);
        if (!dropped_ && beforeShield > 0.0f && shieldHp <= 0.0f && hp > 0.0f) {
            StartDrop();
        }
        return dealt;
    }

    void OnStep(BattleWorld& world) override {
        if (!alive || world.IsPaused()) {
            return;
        }
        if (!dropped_ && shieldHp <= 0.0f && hp > 0.0f) {
            StartDrop();
        }
        if (dropped_ && state == EnemyState::Acting) {
            EnemyBase::OnStep(world);
            if (hp <= 0.0f || isFrozen || isStun || isScare) {
                return;
            }
            ++dropTimer_;
            if (dropTimer_ >= (isSlowdown ? 120 : 60)) {
                state = EnemyState::Normal;
                timer = 0;
                spriteName = "spr_zombie_with_flower_pot";
                moveSpeed = 0.90f;
                atkCycle = 18;
            }
            return;
        }
        if (shieldHp > 0.0f) {
            spriteName = "spr_zombie_with_flower_pot_shield";
            moveSpeed = 0.36f;
            atkCycle = 36;
        } else {
            spriteName = "spr_zombie_with_flower_pot";
            moveSpeed = 0.90f;
            atkCycle = 18;
        }
        EnemyBase::OnStep(world);
    }

private:
    void StartDrop() {
        dropped_ = true;
        dropTimer_ = 0;
        state = EnemyState::Acting;
        timer = 0;
        spriteName = "spr_zombie_with_flower_pot_drop";
        moveSpeed = 0.90f;
        atkCycle = 18;
        // atk remains unchanged (attack speed doubled via atkCycle only).
    }

    bool dropped_ = false;
    int dropTimer_ = 0;
};

// ---------------------------------------------------------------------------
// 5. Machine Mouse: 60-frame fuse on contact with a card (dies without
//    exploding if killed during fuse). Explosion hits all non-player cards
//    in row +/- 1 within 200px for 900 damage.
// ---------------------------------------------------------------------------
class MachineMouse final : public EnemyBase {
public:
    MachineMouse() {
        hp = 170.0f;
        maxHp = 170.0f;
        moveSpeed = 0.60f;
        atk = 900.0f;
        atkCycle = 36;
        attackRange = 90.0f;
        ashProof = false;
        feature = TargetFeature::Land;
        spriteName = "spr_machine_mouse";
    }

    void OnCreate(BattleWorld& world) override {
        EnemyBase::OnCreate(world);
        fusing_ = false;
        fuseTimer_ = 0;
        spriteName = "spr_machine_mouse";
        feature = TargetFeature::Land;
    }

    void OnStep(BattleWorld& world) override {
        if (!alive || world.IsPaused()) {
            return;
        }
        if (fusing_) {
            if (hp <= 0.0f) {
                fusing_ = false;
                fuseTimer_ = 0;
                state = EnemyState::Normal;
                EnemyBase::OnStep(world);
                return;
            }
            state = EnemyState::Acting;
            EnemyBase::OnStep(world);
            if (hp <= 0.0f) {
                // Death during fuse cancels the explosion.
                fusing_ = false;
                fuseTimer_ = 0;
                state = EnemyState::Dead;
                return;
            }
            if (isFrozen || isStun || isScare) {
                return;
            }
            ++fuseTimer_;
            if (fuseTimer_ >= (isSlowdown ? 120 : 60)) {
                Explode(world);
            }
            return;
        }

        spriteName = "spr_machine_mouse";
        if (state == EnemyState::Attack) {
            BeginFuse();
            state = EnemyState::Acting;
            EnemyBase::OnStep(world);
            if (hp <= 0.0f) {
                fusing_ = false;
                state = EnemyState::Dead;
            }
            return;
        }

        EnemyBase::OnStep(world);
        if (alive && hp > 0.0f && state == EnemyState::Attack) {
            BeginFuse();
            state = EnemyState::Acting;
        }
    }

private:
    void BeginFuse() {
        fusing_ = true;
        fuseTimer_ = 0;
        spriteName = "spr_machine_mouse";
    }

    void Explode(BattleWorld& world) {
        if (!alive) {
            return;
        }
        const float cx = x;
        const float cy = y;
        const int explodeRow = gridRow;
        BattleEventBus::Instance().EmitSfx("snd_coke_bomb_explode", 0.9f);
        BattleEventBus::Instance().EmitVfx("spr_machine_mouse_explode", cx, cy, 1.4f, 35);

        std::vector<EntityId> targets;
        const auto& cards = world.GetCards();
        targets.reserve(cards.size());
        for (const auto& c : cards) {
            if (c && c->alive && c->hp > 0.0f && c->cardId != "player") {
                targets.push_back(c->id);
            }
        }
        const float maxDistSq = 200.0f * 200.0f;
        for (EntityId cid : targets) {
            CardBase* c = world.FindCard(cid);
            if (c == nullptr || !c->alive || c->hp <= 0.0f) {
                continue;
            }
            if (c->gridRow < explodeRow - 1 || c->gridRow > explodeRow + 1) {
                continue;
            }
            const float dx = c->x - cx;
            const float dy = c->y - cy;
            if (dx * dx + dy * dy > maxDistSq) {
                continue;
            }
            c->OnDamaged(world, 900.0f);
        }
        alive = false;
        state = EnemyState::Dead;
    }

    bool fusing_ = false;
    int fuseTimer_ = 0;
};

// ---------------------------------------------------------------------------
// 6. Ninja Mouse: opening dash at 1.20 speed (max 270 frames or stops at a
//    card) -> 0.27 speed; maintains EntityId references for front/back/up/down
//    minion_mouse slots (up/down only non-water rows) with 15s cooldown.
// ---------------------------------------------------------------------------
class NinjaMouse final : public EnemyBase {
public:
    NinjaMouse() {
        hp = 240.0f;
        maxHp = 240.0f;
        moveSpeed = 1.20f;
        atk = 10.0f;
        atkCycle = 36;
        attackRange = 90.0f;
        ashProof = false;
        feature = TargetFeature::Land;
        spriteName = "spr_ninja_mouse_summon";
    }

    void OnCreate(BattleWorld& world) override {
        EnemyBase::OnCreate(world);
        dashing_ = true;
        summoning_ = false;
        dashTimer_ = 0;
        summonAnimTimer_ = 0;
        summonCooldown_ = 900;
        instLeft_ = kInvalidEntityId;
        instRight_ = kInvalidEntityId;
        instUp_ = kInvalidEntityId;
        instDown_ = kInvalidEntityId;
        moveSpeed = 1.20f;
        spriteName = "spr_ninja_mouse_summon";
        feature = TargetFeature::Land;
    }

    void OnStep(BattleWorld& world) override {
        if (!alive || world.IsPaused()) {
            return;
        }
        if (dashing_) {
            state = EnemyState::Normal;
            moveSpeed = 1.20f;
            spriteName = "spr_ninja_mouse_summon";
            EnemyBase::OnStep(world);
            if (hp <= 0.0f) {
                dashing_ = false;
                spriteName = "spr_ninja_mouse";
                return;
            }
            if (isFrozen || isStun || isScare) {
                return;
            }
            ++dashTimer_;
            if (state == EnemyState::Attack || dashTimer_ >= (isSlowdown ? 540 : 270)) {
                if (CardBase* target = world.FindCard(targetCardId)) {
                    if (target->alive && !target->invincible) {
                        target->OnDamaged(world, 10.0f);
                        BattleEventBus::Instance().EmitSfx("snd_chomp1", 0.65f);
                    }
                }
                dashing_ = false;
                summoning_ = true;
                summonAnimTimer_ = 0;
                moveSpeed = 0.27f;
                spriteName = "spr_ninja_mouse_summon";
                state = EnemyState::Acting;
                targetCardId = kInvalidEntityId;
                timer = 0;
            }
            return;
        }

        if (summoning_) {
            state = EnemyState::Acting;
            spriteName = "spr_ninja_mouse_summon";
            EnemyBase::OnStep(world);
            if (hp <= 0.0f) {
                summoning_ = false;
                spriteName = "spr_ninja_mouse";
                state = EnemyState::Dead;
                return;
            }
            if (isFrozen || isStun || isScare) {
                return;
            }
            ++summonAnimTimer_;
            const int summonDur = (isSlowdown ? 12 : 6) * 16;
            if (summonAnimTimer_ >= summonDur) {
                SummonMissingSlots(world);
                summoning_ = false;
                summonAnimTimer_ = 0;
                summonCooldown_ = 900;
                state = EnemyState::Normal;
                spriteName = "spr_ninja_mouse";
                timer = 0;
            }
            return;
        }

        moveSpeed = 0.27f;
        spriteName = "spr_ninja_mouse";
        EnemyBase::OnStep(world);
        if (hp <= 0.0f) {
            return;
        }
        if (!isFrozen && !isStun && !isScare) {
            if (summonCooldown_ > 0) {
                --summonCooldown_;
            }
            if (summonCooldown_ <= 0 && HasMissingSummonSlot(world)) {
                summoning_ = true;
                summonAnimTimer_ = 0;
                state = EnemyState::Acting;
                spriteName = "spr_ninja_mouse_summon";
                targetCardId = kInvalidEntityId;
                timer = 0;
            }
        }
    }

private:
    bool SlotAlive(BattleWorld& world, EntityId id) const {
        if (id == kInvalidEntityId) {
            return false;
        }
        EnemyBase* e = world.FindEnemy(id);
        return e != nullptr && e->alive && e->hp > 0.0f;
    }

    bool UpEligible(BattleWorld& world) const {
        return gridRow > 0 && !IsWaterRow(world, gridRow - 1);
    }

    bool DownEligible(BattleWorld& world) const {
        return gridRow < world.GetRows() - 1 && !IsWaterRow(world, gridRow + 1);
    }

    bool HasMissingSummonSlot(BattleWorld& world) {
        if (!SlotAlive(world, instLeft_)) {
            return true;
        }
        if (!SlotAlive(world, instRight_)) {
            return true;
        }
        if (UpEligible(world) && !SlotAlive(world, instUp_)) {
            return true;
        }
        if (DownEligible(world) && !SlotAlive(world, instDown_)) {
            return true;
        }
        return false;
    }

    void RefreshSlots(BattleWorld& world) {
        if (!SlotAlive(world, instLeft_)) instLeft_ = kInvalidEntityId;
        if (!SlotAlive(world, instRight_)) instRight_ = kInvalidEntityId;
        if (!SlotAlive(world, instUp_)) instUp_ = kInvalidEntityId;
        if (!SlotAlive(world, instDown_)) instDown_ = kInvalidEntityId;
    }

    void SummonMissingSlots(BattleWorld& world) {
        RefreshSlots(world);
        if (instLeft_ == kInvalidEntityId) {
            const EntityId id = world.SpawnEnemy("minion_mouse", gridRow, x - 100.0f, 1.0f);
            if (id != kInvalidEntityId) instLeft_ = id;
        }
        if (instRight_ == kInvalidEntityId) {
            const EntityId id = world.SpawnEnemy("minion_mouse", gridRow, x + 100.0f, 1.0f);
            if (id != kInvalidEntityId) instRight_ = id;
        }
        if (UpEligible(world) && instUp_ == kInvalidEntityId) {
            const EntityId id = world.SpawnEnemy("minion_mouse", gridRow - 1, x, 1.0f);
            if (id != kInvalidEntityId) instUp_ = id;
        }
        if (DownEligible(world) && instDown_ == kInvalidEntityId) {
            const EntityId id = world.SpawnEnemy("minion_mouse", gridRow + 1, x, 1.0f);
            if (id != kInvalidEntityId) instDown_ = id;
        }
    }

    bool dashing_ = true;
    bool summoning_ = false;
    int dashTimer_ = 0;
    int summonAnimTimer_ = 0;
    int summonCooldown_ = 900;
    EntityId instLeft_ = kInvalidEntityId;
    EntityId instRight_ = kInvalidEntityId;
    EntityId instUp_ = kInvalidEntityId;
    EntityId instDown_ = kInvalidEntityId;
};

// ---------------------------------------------------------------------------
// 7. Diver Mouse: land (spr_diver_mouse_land) -> enter water with
//    snd_enter_water (spr_diver_mouse_enter) -> swim (spr_diver_mouse).
//    While submerged and not eating it only takes Lobbed / Ash / TrueDamage.
//    Eating surfaces with spr_diver_mouse_up.
// ---------------------------------------------------------------------------
class DiverMouse final : public EnemyBase {
public:
    DiverMouse() {
        hp = 100.0f;
        maxHp = 100.0f;
        moveSpeed = 0.60f;
        atk = 10.0f;
        atkCycle = 36;
        attackRange = 90.0f;
        ashProof = false;
        specialAsh = true;
        feature = TargetFeature::Water;
        spriteName = "spr_diver_mouse_land";
    }

    void OnCreate(BattleWorld& world) override {
        EnemyBase::OnCreate(world);
        entering_ = false;
        entered_ = false;
        enterTimer_ = 0;
        spriteName = "spr_diver_mouse_land";
        feature = TargetFeature::Water;
        ashProof = false;
        specialAsh = true;
    }

    float OnTakeDamage(BattleWorld& world, float amount, DamageType type) override {
        const GridCoord gc = world.WorldToGrid(x, y);
        const GridCell* cell = world.GetCell(gc.col, gc.row);
        const bool inWater = cell != nullptr && cell->terrain == TerrainType::Water;
        const bool submerged = entered_ && !entering_ && inWater &&
                               state != EnemyState::Attack &&
                               !isFrozen && !isStun;
        if (submerged) {
            if (type != DamageType::Lobbed &&
                type != DamageType::Ash &&
                type != DamageType::TrueDamage) {
                return 0.0f;
            }
        }
        return EnemyBase::OnTakeDamage(world, amount, type);
    }

    void OnStep(BattleWorld& world) override {
        if (!alive || world.IsPaused()) {
            return;
        }
        if (entering_) {
            state = EnemyState::Acting;
            EnemyBase::OnStep(world);
            if (hp <= 0.0f) {
                entering_ = false;
                return;
            }
            if (isFrozen || isStun || isScare) {
                return;
            }
            x -= isSlowdown ? moveSpeed * 0.5f : moveSpeed;
            ++enterTimer_;
            if (enterTimer_ >= (isSlowdown ? 108 : 54)) {
                entering_ = false;
                entered_ = true;
                state = EnemyState::Normal;
                timer = 0;
                spriteName = "spr_diver_mouse";
            }
            return;
        }

        const GridCoord gc = world.WorldToGrid(x, y);
        const GridCell* cell = world.GetCell(gc.col, gc.row);
        const bool inWater = cell != nullptr && cell->terrain == TerrainType::Water;
        if (!entered_ && inWater) {
            entering_ = true;
            enterTimer_ = 0;
            state = EnemyState::Acting;
            spriteName = "spr_diver_mouse_enter";
            BattleEventBus::Instance().EmitSfx("snd_enter_water", 0.85f);
            EnemyBase::OnStep(world);
            return;
        }

        if (!entered_) {
            spriteName = "spr_diver_mouse_land";
        } else {
            spriteName = (state == EnemyState::Attack) ? "spr_diver_mouse_up" : "spr_diver_mouse";
        }
        EnemyBase::OnStep(world);
        if (entered_) {
            spriteName = (state == EnemyState::Attack) ? "spr_diver_mouse_up" : "spr_diver_mouse";
        } else {
            spriteName = "spr_diver_mouse_land";
        }
    }

private:
    bool entering_ = false;
    bool entered_ = false;
    int enterTimer_ = 0;
};

// ---------------------------------------------------------------------------
// BOSS Sub-entities (not present in enemies.json -> self-contained stats)
// ---------------------------------------------------------------------------

// Mario Pipeline: 600 HP pipe obstacle; blocks its cell and restores terrain.
class MarioPipelineEnemy final : public EnemyBase {
public:
    MarioPipelineEnemy() {
        hp = 600.0f;
        maxHp = 600.0f;
        moveSpeed = 0.0f;
        atk = 0.0f;
        atkCycle = 36;
        attackRange = 0.0f;
        ashProof = false;
        specialAsh = true;
        feature = TargetFeature::Land;
        spriteName = "spr_mario_pipeline_land";
        canUseLadder = false;
    }

    void OnCreate(BattleWorld& world) override {
        EnemyBase::OnCreate(world);
        hp = 600.0f;
        maxHp = 600.0f;
        moveSpeed = 0.0f;
        atk = 0.0f;
        atkCycle = 36;
        attackRange = 0.0f;
        ashProof = false;
        specialAsh = true;
        canUseLadder = false;
        feature = TargetFeature::Land;
        spriteName = "spr_mario_pipeline_land";
        phaseTimer_ = 0;
        restored_ = false;
        terrainSaved_ = false;
        caveLinked_ = false;
        linkedCaveCol_ = -1;
        linkedCaveRow_ = -1;
        linkedCaveOrig_ = TerrainType::Normal;

        int col = gridCol;
        int row = gridRow;
        const GridCoord gc = world.WorldToGrid(x, y);
        if (world.IsInsideGrid(gc.col, gc.row)) {
            col = gc.col;
            row = gc.row;
            gridCol = col;
            gridRow = row;
        }
        if (world.IsInsideGrid(col, row)) {
            const GridCell* cell = world.GetCell(col, row);
            const TerrainType orig = cell ? cell->terrain : TerrainType::Normal;
            const bool waterRow = IsWaterRow(world, row);
            const bool isWater = (orig == TerrainType::Water) || waterRow;
            feature = isWater ? TargetFeature::Water : TargetFeature::Land;
            spriteName = isWater ? "spr_mario_pipeline_water" : "spr_mario_pipeline_land";
            savedCol_ = col;
            savedRow_ = row;
            originalTerrain_ = (orig == TerrainType::Blocked) ? TerrainType::Normal : orig;
            terrainSaved_ = true;
            if (orig != TerrainType::Blocked) {
                world.SetCellTerrain(col, row, TerrainType::Blocked);
            }
        }
    }

    void SetLinkedCave(int col, int row, TerrainType origTerrain) {
        linkedCaveCol_ = col;
        linkedCaveRow_ = row;
        linkedCaveOrig_ = origTerrain;
        caveLinked_ = true;
    }

    void RestoreTerrain(BattleWorld& world) {
        if (terrainSaved_ && !restored_) {
            restored_ = true;
            world.SetCellTerrain(savedCol_, savedRow_, originalTerrain_);
        }
        if (caveLinked_) {
            caveLinked_ = false;
            world.SetCellTerrain(linkedCaveCol_, linkedCaveRow_, linkedCaveOrig_);
        }
    }

    float OnTakeDamage(BattleWorld& world, float amount, DamageType type) override {
        const float dealt = EnemyBase::OnTakeDamage(world, amount, type);
        if (hp <= 0.0f) {
            RestoreTerrain(world);
        }
        return dealt;
    }

    void OnStep(BattleWorld& world) override {
        if (!alive || world.IsPaused()) {
            return;
        }
        frozenTimer = 0;
        isFrozen = false;
        stunTimer = 0;
        isStun = false;
        scareTimer = 0;
        isScare = false;
        if (flashValue > 0.0f) {
            flashValue = std::max(0.0f, flashValue - 10.0f);
        }
        if (hp <= 0.0f) {
            RestoreTerrain(world);
            alive = false;
            state = EnemyState::Dead;
            return;
        }
        ++phaseTimer_;
    }

    void OnDie(BattleWorld& world) override {
        RestoreTerrain(world);
    }

private:
    int phaseTimer_ = 0;
    int savedCol_ = -1;
    int savedRow_ = -1;
    TerrainType originalTerrain_ = TerrainType::Normal;
    bool terrainSaved_ = false;
    bool restored_ = false;
    bool caveLinked_ = false;
    int linkedCaveCol_ = -1;
    int linkedCaveRow_ = -1;
    TerrainType linkedCaveOrig_ = TerrainType::Normal;
};

// Pharaoh Coffin: 600 HP, hatches a 200 HP mummy_mouse after landing/opening.
class PharaohCoffinEnemy final : public EnemyBase {
public:
    PharaohCoffinEnemy() {
        hp = 600.0f;
        maxHp = 600.0f;
        moveSpeed = 0.0f;
        atk = 0.0f;
        atkCycle = 36;
        attackRange = 0.0f;
        ashProof = false;
        specialAsh = true;
        feature = TargetFeature::Land;
        spriteName = "spr_pharaoh_coffin";
        canUseLadder = false;
    }

    void OnCreate(BattleWorld& world) override {
        EnemyBase::OnCreate(world);
        hp = 600.0f;
        maxHp = 600.0f;
        moveSpeed = 0.0f;
        atk = 0.0f;
        atkCycle = 36;
        attackRange = 0.0f;
        ashProof = false;
        specialAsh = true;
        canUseLadder = false;
        feature = TargetFeature::Land;
        spriteName = "spr_pharaoh_coffin";
        phase_ = 0;
        phaseTimer_ = 0;
        spawnedMummy_ = false;
        terrainClaimed_ = false;
        restored_ = false;
        savedCol_ = -1;
        savedRow_ = -1;
        originalTerrain_ = TerrainType::Normal;
        drawAlpha = 0.0f;
        state = EnemyState::Appear;
    }

    void RestoreTerrain(BattleWorld& world) {
        if (terrainClaimed_ && !restored_) {
            restored_ = true;
            if (GridCell* cell = world.GetCellMutable(savedCol_, savedRow_)) {
                if (cell->terrain == TerrainType::Blocked) {
                    cell->terrain = originalTerrain_;
                }
            }
        }
    }

    float OnTakeDamage(BattleWorld& world, float amount, DamageType type) override {
        const float dealt = EnemyBase::OnTakeDamage(world, amount, type);
        if (hp <= 0.0f) {
            RestoreTerrain(world);
        }
        return dealt;
    }

    void OnStep(BattleWorld& world) override {
        if (!alive || world.IsPaused()) {
            return;
        }
        frozenTimer = 0;
        isFrozen = false;
        stunTimer = 0;
        isStun = false;
        scareTimer = 0;
        isScare = false;
        if (state != EnemyState::Appear && phase_ == 0) {
            phase_ = 1;
            phaseTimer_ = 0;
            drawAlpha = 1.0f;
        }
        if (!terrainClaimed_ && state != EnemyState::Appear) {
            const GridCoord gc = world.WorldToGrid(x, y);
            const int col = gc.valid ? gc.col : gridCol;
            const int row = gc.valid ? gc.row : gridRow;
            if (world.IsInsideGrid(col, row)) {
                if (GridCell* cell = world.GetCellMutable(col, row)) {
                    if (cell->terrain != TerrainType::Blocked) {
                        originalTerrain_ = cell->terrain;
                        cell->terrain = TerrainType::Blocked;
                        savedCol_ = col;
                        savedRow_ = row;
                        terrainClaimed_ = true;
                    }
                }
                gridCol = col;
                gridRow = row;
            }
        }
        if (flashValue > 0.0f) {
            flashValue = std::max(0.0f, flashValue - 10.0f);
        }
        if (hp <= 0.0f) {
            RestoreTerrain(world);
            alive = false;
            state = EnemyState::Dead;
            return;
        }
        ++phaseTimer_;
        if (phase_ == 0) {
            state = EnemyState::Appear;
            drawAlpha = std::min(1.0f, drawAlpha + 0.034f);
            if (phaseTimer_ >= 30) {
                phase_ = 1;
                phaseTimer_ = 0;
                drawAlpha = 1.0f;
                state = EnemyState::Idle;
                const GridCoord gc = world.WorldToGrid(x, y);
                const int col = gc.valid ? gc.col : gridCol;
                const int row = gc.valid ? gc.row : gridRow;
                if (!terrainClaimed_ && world.IsInsideGrid(col, row)) {
                    if (GridCell* cell = world.GetCellMutable(col, row)) {
                        if (cell->terrain != TerrainType::Blocked) {
                            originalTerrain_ = cell->terrain;
                            cell->terrain = TerrainType::Blocked;
                            savedCol_ = col;
                            savedRow_ = row;
                            terrainClaimed_ = true;
                        }
                    }
                    gridCol = col;
                    gridRow = row;
                }
            }
        } else if (phase_ == 1) {
            if (phaseTimer_ >= 119 && !spawnedMummy_) {
                spawnedMummy_ = true;
                world.SpawnEnemy("mummy_mouse", gridRow, x - 30.0f, 1.0f);
                phase_ = 2;
                phaseTimer_ = 0;
            }
        } else {
            drawAlpha = 1.0f;
        }
    }

    void OnDie(BattleWorld& world) override {
        RestoreTerrain(world);
    }

private:
    int phase_ = 0;
    int phaseTimer_ = 0;
    bool spawnedMummy_ = false;
    int savedCol_ = -1;
    int savedRow_ = -1;
    TerrainType originalTerrain_ = TerrainType::Normal;
    bool terrainClaimed_ = false;
    bool restored_ = false;
};

// Mummy Mouse: 200 HP mummy released by pharaoh_coffin.
class MummyMouseEnemy final : public EnemyBase {
public:
    MummyMouseEnemy() {
        hp = 200.0f;
        maxHp = 200.0f;
        moveSpeed = 0.32f;
        atk = 10.0f;
        atkCycle = 36;
        attackRange = 90.0f;
        ashProof = false;
        feature = TargetFeature::Land;
        spriteName = "spr_mummy_mouse";
    }

    void OnCreate(BattleWorld& world) override {
        EnemyBase::OnCreate(world);
        if (world.FindEnemyDef(enemyId) == nullptr) {
            hp = 200.0f;
            maxHp = 200.0f;
            moveSpeed = 0.32f;
            atk = 10.0f;
            atkCycle = 36;
            attackRange = 90.0f;
            ashProof = false;
            feature = TargetFeature::Land;
            spriteName = "spr_mummy_mouse";
        }
    }

    void OnStep(BattleWorld& world) override {
        if (!alive || world.IsPaused()) {
            return;
        }
        spriteName = "spr_mummy_mouse";
        EnemyBase::OnStep(world);
    }
};

// Pharaoh Bandage: temporary 30s Blocked cell trap; restores original terrain
// on expiry or destruction.
class PharaohBandageEnemy final : public EnemyBase {
public:
    PharaohBandageEnemy() {
        hp = 100.0f;
        maxHp = 100.0f;
        moveSpeed = 0.0f;
        atk = 0.0f;
        atkCycle = 36;
        attackRange = 0.0f;
        ashProof = false;
        specialAsh = true;
        feature = TargetFeature::Land;
        spriteName = "spr_pharaoh_bandage";
        canUseLadder = false;
    }

    void OnCreate(BattleWorld& world) override {
        EnemyBase::OnCreate(world);
        hp = 100.0f;
        maxHp = 100.0f;
        moveSpeed = 0.0f;
        atk = 0.0f;
        atkCycle = 36;
        attackRange = 0.0f;
        ashProof = false;
        specialAsh = true;
        canUseLadder = false;
        feature = TargetFeature::Land;
        spriteName = "spr_pharaoh_bandage";
        trapTimer_ = 0;
        restored_ = false;
        terrainSaved_ = false;
        drawAlpha = 1.0f;

        int col = gridCol;
        int row = gridRow;
        const GridCoord gc = world.WorldToGrid(x, y);
        if (world.IsInsideGrid(gc.col, gc.row)) {
            col = gc.col;
            row = gc.row;
            gridCol = col;
            gridRow = row;
        }
        if (world.IsInsideGrid(col, row)) {
            const GridCell* cell = world.GetCell(col, row);
            originalTerrain_ = cell ? cell->terrain : TerrainType::Normal;
            savedCol_ = col;
            savedRow_ = row;
            terrainSaved_ = true;
            if (originalTerrain_ != TerrainType::Blocked) {
                world.SetCellTerrain(col, row, TerrainType::Blocked);
            }
        }
    }

    void RestoreTerrain(BattleWorld& world) {
        if (terrainSaved_ && !restored_) {
            restored_ = true;
            world.SetCellTerrain(savedCol_, savedRow_, originalTerrain_);
        }
    }

    float OnTakeDamage(BattleWorld& world, float amount, DamageType type) override {
        const float dealt = EnemyBase::OnTakeDamage(world, amount, type);
        if (hp <= 0.0f) {
            RestoreTerrain(world);
        }
        return dealt;
    }

    void OnStep(BattleWorld& world) override {
        if (!alive || world.IsPaused()) {
            return;
        }
        frozenTimer = 0;
        isFrozen = false;
        stunTimer = 0;
        isStun = false;
        scareTimer = 0;
        isScare = false;
        if (flashValue > 0.0f) {
            flashValue = std::max(0.0f, flashValue - 10.0f);
        }
        if (hp <= 0.0f) {
            RestoreTerrain(world);
            alive = false;
            state = EnemyState::Dead;
            return;
        }
        ++trapTimer_;
        if (trapTimer_ >= 30 * 60) {
            RestoreTerrain(world);
            drawAlpha = std::max(0.0f, drawAlpha - 0.1f);
            if (drawAlpha <= 0.0f) {
                alive = false;
                state = EnemyState::Dead;
            }
        }
    }

    void OnDie(BattleWorld& world) override {
        RestoreTerrain(world);
    }

private:
    int trapTimer_ = 0;
    int savedCol_ = -1;
    int savedRow_ = -1;
    TerrainType originalTerrain_ = TerrainType::Normal;
    bool terrainSaved_ = false;
    bool restored_ = false;
};

// ---------------------------------------------------------------------------
// Delicious Island Temple 3-BOSS multi-phase base
// ---------------------------------------------------------------------------
class DeliciousTempleBossBase : public EnemyBase {
public:
    DeliciousTempleBossBase(std::string defaultId, std::string appearSpr,
                            std::string idleSpr, std::string deathSpr, float baseHp)
        : defaultId_(std::move(defaultId)),
          appearSpr_(std::move(appearSpr)),
          idleSpr_(std::move(idleSpr)),
          deathSpr_(std::move(deathSpr)),
          baseHp_(baseHp) {}

    void OnCreate(BattleWorld& world) override {
        EnemyBase::OnCreate(world);
        if (enemyId.empty()) {
            enemyId = defaultId_;
        }
        isBoss = true;
        ashProof = true;
        giantType = true;
        moveSpeed = 0.0f;
        if (hp < baseHp_ * 0.5f) {
            hp = baseHp_;
        }
        if (maxHp < baseHp_ * 0.5f) {
            maxHp = baseHp_;
        }
        if (maxHp < hp) {
            maxHp = hp;
        }
        frozenTimer = 0;
        stunTimer = 0;
        scareTimer = 0;
        isFrozen = false;
        isStun = false;
        isScare = false;
        targetCardId = kInvalidEntityId;
        drawAlpha = 1.0f;

        const int rows = std::max(1, world.GetRows());
        if (gridRow < 0 || gridRow >= rows) {
            gridRow = 0;
        }
        PlaceAtAnchor(world, gridRow);
        bossState = BossState::Appear;
        observedState_ = BossState::Appear;
        timer = 0;
        ResetForState(world, bossState);
    }

    void OnStep(BattleWorld& world) override {
        if (!alive || world.IsPaused()) {
            return;
        }
        // BOSSes are immune to freeze / stun / scare every frame.
        frozenTimer = 0;
        stunTimer = 0;
        scareTimer = 0;
        isFrozen = false;
        isStun = false;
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

        if (hp <= 0.0f) {
            if (bossState != BossState::Death) {
                bossState = BossState::Death;
                observedState_ = BossState::Death;
                timer = 0;
                spriteName = deathSpr_;
                targetCardId = kInvalidEntityId;
                OnBossDeathStart(world);
            }
            ++timer;
            drawAlpha = std::max(0.0f, drawAlpha - 0.1f);
            if (drawAlpha <= 0.0f && alive) {
                alive = false;
                OnDie(world);
            }
            return;
        }

        if (bossState != observedState_) {
            observedState_ = bossState;
            ResetForState(world, bossState);
        }

        ++timer;
        UpdateOngoing(world);

        switch (bossState) {
            case BossState::Appear:
                drawAlpha = 1.0f;
                if (timer >= AppearDuration()) {
                    ChangeBossState(world, BossState::Idle);
                }
                break;

            case BossState::Idle:
                drawAlpha = 1.0f;
                if (timer >= IdleWait()) {
                    const int pick = world.NextRandomInt(1, 100);
                    ChangeBossState(world, pick <= 50 ? BossState::Skill1 : BossState::Skill2);
                }
                break;

            case BossState::Disappear: {
                const float fadeFrames = 30.0f;
                if (timer < static_cast<int>(fadeFrames)) {
                    drawAlpha = std::max(0.0f, 1.0f - static_cast<float>(timer) / fadeFrames);
                } else {
                    drawAlpha = 0.0f;
                }
                if (timer >= DisappearDuration()) {
                    const int rows = std::max(1, world.GetRows());
                    int newRow = 0;
                    if (rows > 1) {
                        newRow = world.NextRandomInt(0, rows - 2);
                        if (newRow >= gridRow) {
                            ++newRow;
                        }
                    }
                    PlaceAtAnchor(world, ClampInt(newRow, 0, rows - 1));
                    drawAlpha = 1.0f;
                    ChangeBossState(world, BossState::Appear);
                }
                break;
            }

            case BossState::Skill1:
            case BossState::Skill2:
            case BossState::Skill3:
            case BossState::Skill4:
                StepSkill(world);
                break;

            default:
                break;
        }
    }

    void OnDie(BattleWorld& world) override {
        BattleEventBus::Instance().EmitSfx("snd_coke_bomb_explode", 0.95f);
        BattleEventBus::Instance().EmitVfx("spr_coke_bomb_explode", x, y, 2.4f, 35);
        OnBossDeathFinish(world);
    }

protected:
    virtual int AppearDuration() const { return 60; }
    virtual int IdleWait() const { return 180; }
    virtual int DisappearFadeFrame() const { return 54; }
    virtual int DisappearDuration() const { return 210; }

    virtual void ResetForState(BattleWorld& world, BossState s) = 0;
    virtual void StepSkill(BattleWorld& world) = 0;
    virtual void UpdateOngoing(BattleWorld& /*world*/) {}
    virtual void OnBossDeathStart(BattleWorld& /*world*/) {}
    virtual void OnBossDeathFinish(BattleWorld& /*world*/) {}

    void ChangeBossState(BattleWorld& world, BossState s) {
        bossState = s;
        observedState_ = s;
        timer = 0;
        ResetForState(world, s);
    }

    void PlaceAtAnchor(BattleWorld& world, int row) {
        gridRow = row;
        const int anchorCol = world.GetCols() + 1;
        gridCol = anchorCol;
        const WorldPos p = world.GridToWorld(anchorCol, row);
        x = p.x - 80.0f;
        y = p.y + 30.0f;
    }

    std::string defaultId_;
    std::string appearSpr_;
    std::string idleSpr_;
    std::string deathSpr_;
    float baseHp_ = 9000.0f;
    BossState observedState_ = BossState::Appear;
};

// ---------------------------------------------------------------------------
// BOSS 1: 洞君 mario_mouse (9000 HP)
//   SKILL1: cave at col 8 (Blocked, portals non-boss enemies to a 600 HP
//           mario_pipeline in col 3..6 of a row with the same water/land
//           property; cave/pipeline destruction restores original terrain).
//   SKILL2: triple jump crushing col 7, 5, 3 in its lane.
// ---------------------------------------------------------------------------
class MarioMouseBoss final : public DeliciousTempleBossBase {
public:
    MarioMouseBoss()
        : DeliciousTempleBossBase("mario_mouse", "spr_mario_mouse_appear",
                                  "spr_mario_mouse_idle", "spr_mario_mouse_death", 9000.0f) {
        enemyId = "mario_mouse";
        isBoss = true;
        ashProof = true;
        feature = TargetFeature::Land;
        spriteName = "spr_mario_mouse_appear";
    }

protected:
    int AppearDuration() const override { return 65; }
    int IdleWait() const override { return 300; }
    int DisappearFadeFrame() const override { return 89; }
    int DisappearDuration() const override { return 210; }

    void ResetForState(BattleWorld& /*world*/, BossState s) override {
        switch (s) {
            case BossState::Appear:
                spriteName = "spr_mario_mouse_appear";
                break;
            case BossState::Idle:
                spriteName = "spr_mario_mouse_idle";
                break;
            case BossState::Skill1:
                spriteName = "spr_mario_mouse_skill_1";
                caveSpawnStep_ = false;
                pipeSpawnStep_ = false;
                break;
            case BossState::Skill2:
                spriteName = "spr_mario_mouse_skill_2";
                jumpTimes_ = 0;
                break;
            case BossState::Disappear:
                spriteName = "spr_mario_mouse_dig_down";
                break;
            case BossState::Death:
                spriteName = "spr_mario_mouse_death";
                break;
            default:
                break;
        }
    }

    void OnBossDeathStart(BattleWorld& /*world*/) override {}
    void OnBossDeathFinish(BattleWorld& world) override {
        CleanupCaveAndPipeline(world);
    }

    void UpdateOngoing(BattleWorld& world) override {
        // Detect pipeline destruction -> restore cave terrain too.
        if (pipelineId_ != kInvalidEntityId) {
            EnemyBase* pipe = world.FindEnemy(pipelineId_);
            if (pipe == nullptr || !pipe->alive || pipe->hp <= 0.0f) {
                pipelineId_ = kInvalidEntityId;
                if (pipeTerrainActive_) {
                    world.SetCellTerrain(pipeCol_, pipeRow_, pipeOrigTerrain_);
                    pipeTerrainActive_ = false;
                }
                if (caveActive_) {
                    world.SetCellTerrain(caveCol_, caveRow_, caveOrigTerrain_);
                    caveActive_ = false;
                    caveTimer_ = 0;
                }
            }
        }
        if (caveActive_) {
            ++caveTimer_;
            if (caveTimer_ >= 60 * 60) {
                CleanupCaveAndPipeline(world);
            }
        }
        // Cave portal: teleport non-boss enemies in the same row to pipeline exit.
        if (caveActive_ && pipelineId_ != kInvalidEntityId) {
            EnemyBase* pipe = world.FindEnemy(pipelineId_);
            if (pipe != nullptr && pipe->alive && pipe->hp > 0.0f) {
                const WorldPos caveCenter = world.GridToWorld(caveCol_, caveRow_);
                const float left = caveCenter.x - kGridCellSizeX * 0.5f;
                const float right = caveCenter.x + kGridCellSizeX * 0.5f;
                const size_t n = world.GetEnemies().size();
                for (size_t i = 0; i < n; ++i) {
                    EnemyBase* e = world.GetEnemies()[i].get();
                    if (e == nullptr || !e->alive || e->hp <= 0.0f) {
                        continue;
                    }
                    if (e == this || e->isBoss || e->enemyId == "mario_pipeline") {
                        continue;
                    }
                    if (e->gridRow != caveRow_) {
                        continue;
                    }
                    if (e->x < left || e->x > right) {
                        continue;
                    }
                    GridCoord pgc = world.WorldToGrid(pipe->x, pipe->y);
                    int prow = pgc.row;
                    int pcol = pgc.col;
                    if (!world.IsInsideGrid(pcol, prow)) {
                        prow = pipe->gridRow;
                        pcol = pipe->gridCol;
                    }
                    if (!world.IsInsideGrid(pcol, prow)) {
                        prow = ClampInt(prow, 0, std::max(0, world.GetRows() - 1));
                        pcol = ClampInt(pcol, 0, std::max(0, world.GetCols() - 1));
                    }
                    const WorldPos target = world.GridToWorld(pcol, prow);
                    e->x = target.x - 50.0f;
                    e->y = target.y;
                    e->gridRow = prow;
                    const GridCoord egc = world.WorldToGrid(e->x, e->y);
                    e->gridCol = egc.col;
                }
            }
        }
    }

    void StepSkill(BattleWorld& world) override {
        if (bossState == BossState::Skill1) {
            spriteName = "spr_mario_mouse_skill_1";
            if (timer >= 180 && !caveSpawnStep_) {
                caveSpawnStep_ = true;
                CleanupCaveAndPipeline(world);
                const int cols = world.GetCols();
                if (cols > 0 && world.GetRows() > 0) {
                    const int cc = ClampInt(8, 0, cols - 1);
                    world.DestroyCardsInCellByEnemy(cc, gridRow, true);
                    const GridCell* cell = world.GetCell(cc, gridRow);
                    caveOrigTerrain_ = cell ? cell->terrain : TerrainType::Normal;
                    caveCol_ = cc;
                    caveRow_ = gridRow;
                    caveOrigWasWater_ = IsWaterRow(world, gridRow) ||
                                        (cell != nullptr && cell->terrain == TerrainType::Water);
                    caveActive_ = true;
                    caveTimer_ = 0;
                    world.SetCellTerrain(cc, gridRow, TerrainType::Blocked);
                }
            }
            if (timer >= 240 && !pipeSpawnStep_) {
                pipeSpawnStep_ = true;
                if (world.GetCols() > 0 && world.GetRows() > 0) {
                    const int pipeRow = ChoosePipelineRow(world);
                    const int loCol = ClampInt(3, 0, world.GetCols() - 1);
                    const int hiCol = ClampInt(6, loCol, world.GetCols() - 1);
                    const int pipeCol = world.NextRandomInt(loCol, hiCol);
                    world.DestroyCardsInCellByEnemy(pipeCol, pipeRow, true);
                    const GridCell* pcell = world.GetCell(pipeCol, pipeRow);
                    pipeCol_ = pipeCol;
                    pipeRow_ = pipeRow;
                    pipeOrigTerrain_ = pcell ? pcell->terrain : TerrainType::Normal;
                    if (pipeOrigTerrain_ == TerrainType::Blocked) {
                        pipeOrigTerrain_ = TerrainType::Normal;
                    }
                    pipeTerrainActive_ = true;
                    const WorldPos p = world.GridToWorld(pipeCol, pipeRow);
                    const EntityId pid = world.SpawnEnemy("mario_pipeline", pipeRow, p.x, 1.0f);
                    if (pid != kInvalidEntityId) {
                        pipelineId_ = pid;
                        if (EnemyBase* pipe = world.FindEnemy(pid)) {
                            pipe->x = p.x;
                            pipe->y = p.y;
                            pipe->gridCol = pipeCol;
                            pipe->gridRow = pipeRow;
                            // Link the cave so destroying the pipeline immediately
                            // restores both the cave and pipeline terrain.
                            if (caveActive_) {
                                if (MarioPipelineEnemy* mp = dynamic_cast<MarioPipelineEnemy*>(pipe)) {
                                    mp->SetLinkedCave(caveCol_, caveRow_, caveOrigTerrain_);
                                }
                            }
                        }
                    } else {
                        pipeTerrainActive_ = false;
                    }
                }
            }
            if (timer >= 300) {
                ChangeBossState(world, BossState::Disappear);
            }
            return;
        }
        if (bossState == BossState::Skill2) {
            spriteName = "spr_mario_mouse_skill_2";
            const int jt = jumpTimes_;
            if (jt >= 0 && jt < 3) {
                if (timer >= 20 + 70 * jt && timer <= 50 + 70 * jt) {
                    if (jt == 0) {
                        x -= 7.6f;
                    } else {
                        x -= kGridCellSizeX * 2.0f / 30.0f;
                    }
                }
                if (timer == 51 + 70 * jt) {
                    ++jumpTimes_;
                    const int eraseCol = ClampInt(9 - jumpTimes_ * 2, 0,
                                                  std::max(0, world.GetCols() - 1));
                    world.DestroyCardsInCellByEnemy(eraseCol, gridRow, true);
                    BattleEventBus::Instance().EmitVfx("spr_coke_bomb_explode",
                                                       world.GridToWorld(eraseCol, gridRow).x,
                                                       world.GridToWorld(eraseCol, gridRow).y,
                                                       1.1f, 35);
                }
            }
            if (jumpTimes_ >= 3) {
                jumpTimes_ = 0;
                ChangeBossState(world, BossState::Disappear);
            }
        }
    }

private:
    int ChoosePipelineRow(BattleWorld& world) {
        const int rows = std::max(1, world.GetRows());
        std::vector<int> candidates;
        candidates.reserve(static_cast<size_t>(rows));
        for (int r = 0; r < rows; ++r) {
            if (IsWaterRow(world, r) == caveOrigWasWater_) {
                candidates.push_back(r);
            }
        }
        if (candidates.empty()) {
            return world.NextRandomInt(0, rows - 1);
        }
        return candidates[static_cast<size_t>(
            world.NextRandomInt(0, static_cast<int>(candidates.size()) - 1))];
    }

    void CleanupCaveAndPipeline(BattleWorld& world) {
        if (pipeTerrainActive_) {
            world.SetCellTerrain(pipeCol_, pipeRow_, pipeOrigTerrain_);
            pipeTerrainActive_ = false;
        }
        if (pipelineId_ != kInvalidEntityId) {
            EnemyBase* pipe = world.FindEnemy(pipelineId_);
            if (pipe != nullptr) {
                pipe->alive = false;
                pipe->hp = 0.0f;
            }
            pipelineId_ = kInvalidEntityId;
        }
        if (caveActive_) {
            world.SetCellTerrain(caveCol_, caveRow_, caveOrigTerrain_);
            caveActive_ = false;
            caveTimer_ = 0;
        }
    }

    bool caveActive_ = false;
    int caveCol_ = 8;
    int caveRow_ = 0;
    TerrainType caveOrigTerrain_ = TerrainType::Normal;
    int caveTimer_ = 0;
    bool caveOrigWasWater_ = false;
    bool caveSpawnStep_ = false;
    bool pipeSpawnStep_ = false;
    EntityId pipelineId_ = kInvalidEntityId;
    int pipeCol_ = -1;
    int pipeRow_ = -1;
    TerrainType pipeOrigTerrain_ = TerrainType::Normal;
    bool pipeTerrainActive_ = false;
    int jumpTimes_ = 0;
};

// ---------------------------------------------------------------------------
// BOSS 2: 阿诺 arno (8000 HP)
//   SKILL1: locks the leftmost non-player card column in its lane and drops a
//           high-arcing bullet to destroy that cell (spr_arno_bullet_effect).
//   SKILL2: skill_2_ready charge -> skill_2 leftward charge crushing col
//           8, 7, 6, 5, 4 in order.
// ---------------------------------------------------------------------------
class ArnoBoss final : public DeliciousTempleBossBase {
public:
    ArnoBoss()
        : DeliciousTempleBossBase("arno", "spr_arno_appear",
                                  "spr_arno_idle", "spr_arno_death", 8000.0f) {
        enemyId = "arno";
        isBoss = true;
        ashProof = true;
        feature = TargetFeature::Land;
        spriteName = "spr_arno_appear";
    }

protected:
    int AppearDuration() const override { return 50; }
    int IdleWait() const override { return 59; }
    int DisappearFadeFrame() const override { return 54; }
    int DisappearDuration() const override { return 210; }

    void ResetForState(BattleWorld& world, BossState s) override {
        switch (s) {
            case BossState::Appear:
                spriteName = "spr_arno_appear";
                break;
            case BossState::Idle:
                spriteName = "spr_arno_idle";
                break;
            case BossState::Skill1:
                spriteName = "spr_arno_skill_1";
                fired_ = false;
                targetCol_ = FindLeftmostCardCol(world, gridRow);
                break;
            case BossState::Skill2:
                spriteName = "spr_arno_skill_2_ready";
                jumpTimes_ = 0;
                break;
            case BossState::Disappear:
                spriteName = "spr_arno_disappear";
                break;
            case BossState::Death:
                spriteName = "spr_arno_death";
                break;
            default:
                break;
        }
    }

    void StepSkill(BattleWorld& world) override {
        if (bossState == BossState::Skill1) {
            spriteName = "spr_arno_skill_1";
            if (!fired_ && timer >= 15 && timer < 60) {
                if (targetCol_ < 0) {
                    targetCol_ = FindLeftmostCardCol(world, gridRow);
                }
                if (targetCol_ >= 0 && targetCol_ < world.GetCols()) {
                    const WorldPos p = world.GridToWorld(targetCol_, gridRow);
                    const float u = static_cast<float>(timer - 15) / 45.0f;
                    const float sx = x - 60.0f;
                    const float sy = y - 180.0f;
                    const float tx = p.x;
                    const float ty = p.y + 22.0f;
                    TransientProjectileVisual vis{};
                    vis.trackKey = (static_cast<uint32_t>(id) << 4u) | 1u;
                    vis.spriteName = "spr_arno_bullet";
                    vis.frame = ((timer - 15) / 4) % 4;
                    vis.x = sx + (tx - sx) * u;
                    vis.y = sy + (ty - sy) * u - 4.0f * 110.0f * u * (1.0f - u);
                    vis.gridRow = gridRow;
                    vis.rotationRad = (30.0f - static_cast<float>(timer - 15)) * (3.14159265f / 180.0f);
                    SpriteAnimSystem::SubmitTransientProjectile(vis);
                }
            }
            if (!fired_ && timer >= 60) {
                fired_ = true;
                if (targetCol_ < 0) {
                    targetCol_ = FindLeftmostCardCol(world, gridRow);
                }
                if (targetCol_ >= 0 && targetCol_ < world.GetCols()) {
                    world.DestroyCardsInCellByEnemy(targetCol_, gridRow, true);
                    const WorldPos p = world.GridToWorld(targetCol_, gridRow);
                    BattleEventBus::Instance().EmitVfx("spr_arno_bullet_effect",
                                                       p.x, p.y + 37.0f, 1.8f, 50);
                    BattleEventBus::Instance().EmitSfx("snd_bullet_explode", 0.85f);
                }
            }
            if (timer >= 300) {
                ChangeBossState(world, BossState::Disappear);
            }
            return;
        }
        if (bossState == BossState::Skill2) {
            if (timer <= 195) {
                spriteName = "spr_arno_skill_2_ready";
            } else {
                spriteName = "spr_arno_skill_2";
                x -= 4.5f;
            }
            if (jumpTimes_ < 5 && timer == 196 + 30 * jumpTimes_) {
                ++jumpTimes_;
                const int eraseCol = ClampInt(9 - jumpTimes_, 0,
                                              std::max(0, world.GetCols() - 1));
                world.DestroyCardsInCellByEnemy(eraseCol, gridRow, true);
            }
            if (jumpTimes_ >= 5) {
                jumpTimes_ = 0;
                ChangeBossState(world, BossState::Disappear);
            }
        }
    }

private:
    int FindLeftmostCardCol(BattleWorld& world, int row) const {
        const int cols = world.GetCols();
        for (int c = 0; c < cols; ++c) {
            const GridCell* cell = world.GetCell(c, row);
            if (cell == nullptr) {
                continue;
            }
            for (int l = 0; l < 4; ++l) {
                const EntityId id = cell->cardLayers[static_cast<size_t>(l)];
                if (id == kInvalidEntityId) {
                    continue;
                }
                CardBase* card = world.FindCard(id);
                if (card != nullptr && card->alive && card->hp > 0.0f &&
                    card->cardId != "player") {
                    return c;
                }
            }
        }
        return -1;
    }

    int targetCol_ = -1;
    bool fired_ = false;
    int jumpTimes_ = 0;
};

// ---------------------------------------------------------------------------
// BOSS 3: 法老原形 temple_pharaoh (12000 HP)
//   SKILL1: 4 distinct random cells in col 4..8 -> destroy cards, drop 600 HP
//           pharaoh_coffin (hatches 200 HP mummy_mouse).
//   SKILL2: 4 distinct random board cells -> destroy cards, spawn temporary
//           30s Blocked trap pharaoh_bandage restoring terrain on expiry/destroy.
// ---------------------------------------------------------------------------
class TemplePharaohBoss final : public DeliciousTempleBossBase {
public:
    TemplePharaohBoss()
        : DeliciousTempleBossBase("temple_pharaoh", "spr_temple_pharaoh_appear",
                                  "spr_temple_pharaoh_idle", "spr_temple_pharaoh_death", 12000.0f) {
        enemyId = "temple_pharaoh";
        isBoss = true;
        ashProof = true;
        feature = TargetFeature::Land;
        spriteName = "spr_temple_pharaoh_appear";
    }

protected:
    int AppearDuration() const override { return 205; }
    int IdleWait() const override { return 180; }
    int DisappearFadeFrame() const override { return 219; }
    int DisappearDuration() const override { return 360; }

    void ResetForState(BattleWorld& world, BossState s) override {
        switch (s) {
            case BossState::Appear:
                spriteName = "spr_temple_pharaoh_appear";
                break;
            case BossState::Idle:
                spriteName = "spr_temple_pharaoh_idle";
                break;
            case BossState::Skill1:
                spriteName = "spr_temple_pharaoh_skill_1_ready";
                retracting_ = false;
                placeIndex_ = 0;
                SelectTargets(world, std::min(4, std::max(0, world.GetCols() - 1)),
                              std::max(0, world.GetCols() - 1));
                break;
            case BossState::Skill2:
                spriteName = "spr_temple_pharaoh_skill_2";
                placeIndex_ = 0;
                SelectTargets(world, 0, std::max(0, world.GetCols() - 1));
                break;
            case BossState::Disappear:
                spriteName = "spr_temple_pharaoh_disappear";
                break;
            case BossState::Death:
                spriteName = "spr_temple_pharaoh_death";
                break;
            default:
                break;
        }
    }

    void StepSkill(BattleWorld& world) override {
        if (bossState == BossState::Skill1) {
            if (!retracting_) {
                spriteName = (timer <= 49) ? "spr_temple_pharaoh_skill_1_ready"
                                           : "spr_temple_pharaoh_skill_1";
                while (placeIndex_ < 4 && timer >= 51 + 110 * placeIndex_) {
                    const int idx = placeIndex_;
                    ++placeIndex_;
                    if (targetsValid_ && idx < 4) {
                        const int col = targetCols_[static_cast<size_t>(idx)];
                        const int row = targetRows_[static_cast<size_t>(idx)];
                        world.DestroyCardsInCellByEnemy(col, row, true);
                        const WorldPos p = world.GridToWorld(col, row);
                        world.SpawnEnemy("pharaoh_coffin", row, p.x, 1.0f);
                    }
                }
                if (placeIndex_ >= 4) {
                    retracting_ = true;
                    timer = 0;
                    spriteName = "spr_temple_pharaoh_skill_1_ready";
                }
            } else {
                spriteName = "spr_temple_pharaoh_skill_1_ready";
                if (timer >= 49) {
                    ChangeBossState(world, BossState::Disappear);
                }
            }
            return;
        }
        if (bossState == BossState::Skill2) {
            spriteName = "spr_temple_pharaoh_skill_2";
            if (!targetsValid_ && placeIndex_ == 0) {
                SelectTargets(world, 0, std::max(0, world.GetCols() - 1));
            }
            while (placeIndex_ < 4 && timer >= 105 + 110 * placeIndex_) {
                const int idx = placeIndex_;
                ++placeIndex_;
                if (targetsValid_ && idx < 4) {
                    const int col = targetCols_[static_cast<size_t>(idx)];
                    const int row = targetRows_[static_cast<size_t>(idx)];
                    world.DestroyCardsInCellByEnemy(col, row, true);
                    const WorldPos p = world.GridToWorld(col, row);
                    const EntityId bid = world.SpawnEnemy("pharaoh_bandage", row, p.x, 1.0f);
                    if (bid != kInvalidEntityId) {
                        if (EnemyBase* be = world.FindEnemy(bid)) {
                            be->x = p.x;
                            be->y = p.y;
                            be->gridCol = col;
                            be->gridRow = row;
                        }
                    }
                }
            }
            if (timer >= 439) {
                placeIndex_ = 0;
                ChangeBossState(world, BossState::Disappear);
            }
        }
    }

private:
    void SelectTargets(BattleWorld& world, int minCol, int maxCol) {
        targetsValid_ = false;
        for (size_t i = 0; i < 4; ++i) {
            targetCols_[i] = 0;
            targetRows_[i] = 0;
        }
        const int cols = world.GetCols();
        const int rows = world.GetRows();
        if (cols <= 0 || rows <= 0) {
            return;
        }
        const int lo = ClampInt(minCol, 0, cols - 1);
        const int hi = ClampInt(maxCol, lo, cols - 1);
        int chosen = 0;
        for (int attempt = 0; attempt < 500 && chosen < 4; ++attempt) {
            const int c = world.NextRandomInt(lo, hi);
            const int r = world.NextRandomInt(0, rows - 1);
            bool dup = false;
            for (int i = 0; i < chosen; ++i) {
                if (targetCols_[static_cast<size_t>(i)] == c &&
                    targetRows_[static_cast<size_t>(i)] == r) {
                    dup = true;
                    break;
                }
            }
            if (!dup) {
                targetCols_[static_cast<size_t>(chosen)] = c;
                targetRows_[static_cast<size_t>(chosen)] = r;
                ++chosen;
            }
        }
        for (int c = lo; c <= hi && chosen < 4; ++c) {
            for (int r = 0; r < rows && chosen < 4; ++r) {
                bool dup = false;
                for (int i = 0; i < chosen; ++i) {
                    if (targetCols_[static_cast<size_t>(i)] == c &&
                        targetRows_[static_cast<size_t>(i)] == r) {
                        dup = true;
                        break;
                    }
                }
                if (!dup) {
                    targetCols_[static_cast<size_t>(chosen)] = c;
                    targetRows_[static_cast<size_t>(chosen)] = r;
                    ++chosen;
                }
            }
        }
        targetsValid_ = (chosen == 4);
    }

    std::array<int, 4> targetCols_{0, 0, 0, 0};
    std::array<int, 4> targetRows_{0, 0, 0, 0};
    int placeIndex_ = 0;
    bool retracting_ = false;
    bool targetsValid_ = false;
};

} // namespace

void RegisterDeliciousEnemies() {
    auto& reg = BehaviorRegistry::Instance();

    reg.RegisterEnemy("skateboard_mouse", []() { return std::make_unique<SkateboardMouse>(); });
    reg.RegisterEnemy("frog_prince_mouse", []() { return std::make_unique<FrogPrinceMouse>(); });
    reg.RegisterEnemy("kangaroo", []() { return std::make_unique<KangarooEnemy>(); });
    reg.RegisterEnemy("zombie_with_flower_pot", []() { return std::make_unique<FlowerPotZombieMouse>(); });
    reg.RegisterEnemy("machine_mouse", []() { return std::make_unique<MachineMouse>(); });
    reg.RegisterEnemy("ninja_mouse", []() { return std::make_unique<NinjaMouse>(); });
    reg.RegisterEnemy("diver_mouse", []() { return std::make_unique<DiverMouse>(); });

    // Temple 3 BOSSes
    reg.RegisterEnemy("mario_mouse", []() { return std::make_unique<MarioMouseBoss>(); });
    reg.RegisterEnemy("arno", []() { return std::make_unique<ArnoBoss>(); });
    reg.RegisterEnemy("temple_pharaoh", []() { return std::make_unique<TemplePharaohBoss>(); });

    // BOSS sub-entities (not in enemies.json)
    reg.RegisterEnemy("mario_pipeline", []() { return std::make_unique<MarioPipelineEnemy>(); });
    reg.RegisterEnemy("pharaoh_coffin", []() { return std::make_unique<PharaohCoffinEnemy>(); });
    reg.RegisterEnemy("mummy_mouse", []() { return std::make_unique<MummyMouseEnemy>(); });
    reg.RegisterEnemy("pharaoh_bandage", []() { return std::make_unique<PharaohBandageEnemy>(); });
}

} // namespace fvm
