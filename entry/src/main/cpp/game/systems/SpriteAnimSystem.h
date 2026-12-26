#pragma once

#include "game/core/EntityBase.h"

#include <string>
#include <vector>

namespace fvm {

class BattleWorld;

struct DyingEnemyVisual {
    EntityId sourceId = kInvalidEntityId;
    std::string spriteName;
    float x = 0.0f;
    float y = 0.0f;
    int gridRow = 0;
    float scaleX = 1.8f;
    float scaleY = 1.8f;
    int startFrame = 0;
    int frameCount = 1;
    int flashSpeed = 6;
    int ageTicks = 0;
    float alpha = 1.0f;
};

struct WaveBannerEvent {
    bool triggered = false;
    bool isEliteWave = false;
    int waveNumber = 0;
};

struct BattleWaveProgressInfo {
    int displayWaveNumber = 0;
    int completedWavesInSegment = 0;
    int segmentTotalWaves = 1;
    float segmentProgress = 0.0f;
    bool inEliteStage = false;
    bool inBossStage = false;
};

struct BulletVisualTransform {
    float rotationRad = 0.0f;
    float scaleX = 1.0f;
    float scaleY = 1.0f;
};

struct ArmorDropVisual {
    std::string spriteName;
    int frame = 0;
    float x = 0.0f;
    float y = 0.0f;
    float vx = 0.0f;
    float vy = 0.0f;
    float gravity = 0.35f;
    float groundY = 0.0f;
    float angleDeg = 0.0f;
    float angularVelDeg = -5.0f;
    float alpha = 1.0f;
    float scale = 1.8f;
    int gridRow = 0;
    bool isShield = false;
    bool inWater = false;
    bool landed = false;
};

struct TransientProjectileVisual {
    uint32_t trackKey = 0;
    std::string spriteName;
    int frame = 0;
    float x = 0.0f;
    float y = 0.0f;
    int gridRow = 0;
    float scaleX = 1.8f;
    float scaleY = 1.8f;
    float rotationRad = 0.0f;
    float alpha = 1.0f;
    float depthOffset = 0.0f;
};

namespace SpriteAnimSystem {

using DyingEnemyVisual = ::fvm::DyingEnemyVisual;
using WaveBannerEvent = ::fvm::WaveBannerEvent;
using BattleWaveProgressInfo = ::fvm::BattleWaveProgressInfo;
using BulletVisualTransform = ::fvm::BulletVisualTransform;
using ArmorDropVisual = ::fvm::ArmorDropVisual;
using TransientProjectileVisual = ::fvm::TransientProjectileVisual;

// Clears per-battle runtime animation state and pending dying/armor visuals.
void ResetBattleState();

// Signals that a card actually executed an attack/production on this tick
// (variant: 0 = primary attack band, 1 = secondary large/poison attack band).
void NotifyCardAttack(EntityId cardEntityId, int variant = 0);

// Returns attack windup duration in 60Hz ticks (attack_anim * current_flash_speed; doubled when slowed).
int GetCardAttackWindupTicks(const CardBase& c);

// Returns true for cards whose *_sleep sprite sheet already embeds Zzz & wake-up frames
// (coffee_pot, oden_pot, rotating_coffee_pot, ice_bucket_bomb, kettle_bomb).
bool HasBuiltInWakeAnim(const CardBase& c);

// Signals that an enemy was ash-executed so no duplicate fall-over corpse is spawned.
void NotifyEnemyAshKilled(EntityId enemyEntityId);

// Steps animIndex for all live cards, enemies, BOSSes, sub-entities, and bullets
// by one unpaused 60Hz logic tick. Must run before BattleWorld::CleanupDeadEntities().
void StepBattleAnimations(BattleWorld& world);

// Drains newly created dying enemy visuals for FvmGameApp::RenderBattle() fade-out rendering.
void DrainNewDyingEnemies(std::vector<DyingEnemyVisual>& out);

// Computes authentic upstream RowGuard frame index (spr_cat 10/4/8, spr_crab 8/6/9, bull 8).
int ComputeRowGuardFrame(const std::string& spriteName, bool isCrab, int stateInt,
                         int timer, int totalFrames);

// Per-bullet rotation (radians) and scale transform hooks for lobbed/curved/homing projectiles.
void SetBulletVisualTransform(EntityId bulletId, float rotationRad,
                              float scaleX = 1.0f, float scaleY = 1.0f);
BulletVisualTransform GetBulletVisualTransform(EntityId bulletId);

// Spawns and drains parabolic spinning armor-drop / knockback visuals (obj_enemy_armor).
void SpawnArmorDropVisual(const std::string& spriteName, int frame,
                          float x, float y, float groundY, int gridRow,
                          bool isShield, bool inWater,
                          float vx = 1.6f, float vy = -4.5f, float gravity = 0.35f);
void DrainNewArmorDrops(std::vector<ArmorDropVisual>& outList);

// Per-tick transient visuals for internal enemy/BOSS projectiles, missiles, boomerangs, and hazards.
uint32_t AllocTransientProjectileKey();
void ClearTransientProjectiles();
void SubmitTransientProjectile(const TransientProjectileVisual& vis);
const std::vector<TransientProjectileVisual>& GetTransientProjectiles();

// Battle session rules (4-tier difficulty 0..3, elite_unlocked wave cutoff, Tower Cake flag)
// and wave banner / flame landing queries implemented in BattleWorld.cpp.
void ConfigureBattleSessionRules(const BattleWorld& world, bool eliteUnlocked,
                                 int difficulty, bool isTowerCake = false);
int GetEffectiveBattleTotalWaves(const BattleWorld& world);
BattleWaveProgressInfo QueryBattleWaveProgress(const BattleWorld& world);
bool DrainWaveBannerEvent(const BattleWorld& world, WaveBannerEvent& outEvent);
bool IsFlameLanded(EntityId flameId);
float GetFlameAlpha(EntityId flameId);

// Round 3 upstream placement/shovel fidelity hooks (implemented in BattleWorld.cpp):
// - ReplaceCardAtLayer: removes only the replaceable card on `layer` (excluding player & Floating)
// - GetBattlePrevPlacedCardId: returns global.prev_place_id for magic_chicken slot cost/cooldown/placement
bool ReplaceCardAtLayer(BattleWorld& world, int col, int row, CardLayer layer);
std::string GetBattlePrevPlacedCardId(const BattleWorld& world);

} // namespace SpriteAnimSystem

} // namespace fvm
