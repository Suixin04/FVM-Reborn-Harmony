#pragma once

#include "engine/RenderBackend.h"
#include "engine/SpriteAtlasManager.h"
#include "engine/TextAtlasCache.h"
#include "engine/UnifiedInput.h"
#include "game/core/BattleWorld.h"
#include "game/core/GameDataTypes.h"
#include "game/systems/ProgressionSystem.h"

#include <cstddef>
#include <cstdint>
#include <string>
#include <unordered_set>
#include <vector>

namespace fvm {

// Stage 2C: Independent battle protagonist, 18 weapons and 18 gems module.
// Owns the deployable "player" CardBase subclass, all independent weapon
// projectile behaviors, weapon/gem runtime state, active gem HUD buttons
// and rendering. Exception-free (-fno-exceptions), 60Hz deterministic.
class BattlePlayerSystem {
public:
    BattlePlayerSystem() = default;

    // Loads equipped main/secondary/super weapons, up to 3 gems per slot,
    // player attire, and registers "player" + all weapon bullets in BehaviorRegistry.
    void ResetForBattle(BattleWorld& world, const SaveData& save, const ProgressionSystem& prog);

    void SetDeployArmed(bool armed);
    bool IsDeployArmed() const { return deployArmed_; }
    bool IsDeployed() const { return deployed_; }

    // Amphibious deploy: non-Void, non-Blocked, Main slot empty, once per battle.
    bool CanDeployAt(const BattleWorld& world, int col, int row) const;
    bool DeployAt(BattleWorld& world, int col, int row);

    // Handles deploy-mode grid clicks, active gem HUD clicks / Z-X-C hotkeys,
    // plus 60Hz player weapon, passive gem and active gem simulation ticks.
    void Step(BattleWorld& world, const InputState& input);

    // Renders deployed main weapon (1.6x, drawX-10, drawY-100, locked to player animIndex),
    // active gem HUD buttons (x=390, y=213+idx*80), cooldown masks, countdowns,
    // star badges, release banners, and gem effects.
    // Optional camShakeX/Y and interpPlayerX/Y (already including footOffset, matching
    // FvmGameApp::RenderBattle interpPlayerWorldX/Y) keep weapon locked during platform
    // interpolation and camera shake.
    void Render(
        IRenderBackend* renderer,
        SpriteAtlasManager* sprites,
        TextAtlasCache* text,
        const BattleWorld& world,
        const InputState& lastInput,
        uint64_t tick,
        float camShakeX = 0.0f,
        float camShakeY = 0.0f,
        float interpPlayerX = -99999.0f,
        float interpPlayerY = -99999.0f
    ) const;

    // True once the deployed player fired a weapon or triggered an active gem.
    bool HasUsedWeaponsOrGems() const { return usedWeaponsOrGems_; }

    // Active gem queries / direct driver for Stage 3 & headless tests.
    bool IsActiveGemTriggered(size_t idx) const;
    bool TriggerActiveGem(BattleWorld& world, size_t idx);

    // Optional helpers for Stage 3 integration / diagnostics.
    size_t GetActiveGemCount() const { return activeGemIndices_.size(); }
    const std::string& GetPlayerSpriteName() const { return attireSprite_; }
    EntityId GetPlayerCardId() const { return playerCardId_; }

private:
    struct GemRuntime {
        GemDef def{};
        int level = 0;
        int cooldownTimer = 0;
        int hudSlot = -1;
        int activeOrdinal = -1;
        bool triggered = false;
    };

    struct SpriteFx {
        std::string sprite;
        float x = 0.0f;
        float y = 0.0f;
        uint64_t startTick = 0;
        int delayTicks = 0;
        int duration = 40;
        float scale = 1.8f;
        float moveVX = 0.0f;
        float moveVY = 0.0f;
        float depth = -498.0f;
    };

    struct BannerFx {
        std::string sprite;
        uint64_t startTick = 0;
    };

    // Runtime configuration copied from ProgressionSystem at ResetForBattle.
    WeaponDef mainWeapon_{};
    WeaponDef secondaryWeapon_{};
    WeaponDef superWeapon_{};
    bool hasMainWeapon_ = false;
    bool hasSecondaryWeapon_ = false;
    bool hasSuperWeapon_ = false;

    std::vector<GemRuntime> mainGems_;
    std::vector<GemRuntime> secondaryGems_;
    std::vector<GemRuntime> superGems_;
    std::vector<size_t> activeGemIndices_;
    std::vector<size_t> hudGemIndices_;

    std::string attireId_;
    std::string attireSprite_ = "spr_player_character";

    // Main weapon slot passive/auto gems.
    bool hasAttackGem_ = false;
    int attackGemLevel_ = 0;
    bool hasFlameRecoverGem_ = false;
    int flameRecoverLevel_ = 0;

    // Secondary slot passives.
    int maxHpBonusShield_ = 0;
    int maxHpBonusHealthGem_ = 0;
    bool hasProduceGem_ = false;
    int produceCycleFrames_ = 0;
    int produceFirstDelayFrames_ = 0;
    int produceFlameValue_ = 5;
    bool produceFirstDone_ = false;
    bool hasSlowDownGem_ = false;
    int slowDownCycleFrames_ = 0;
    bool hasBleedGem_ = false;
    float bleedDamage_ = 0.0f;
    bool hasGuardGem_ = false;
    float guardMaxHpIncrease_ = 0.0f;
    bool hasStrengthGem_ = false;
    float strengthAtkRatio_ = 0.0f;
    std::unordered_set<EntityId> guardBuffedCards_;
    std::unordered_set<EntityId> strengthBuffedCards_;

    // Super slot passives.
    bool hasGaleGem_ = false;
    int galeLevel_ = 0;
    bool hasPowerGem_ = false;
    int powerLevel_ = 0;
    bool hasTransformGem_ = false;
    int transformFlameValue_ = 0;
    bool hasIceGem_ = false;
    int iceSlowFrames_ = 0;

    // Battle / deployment state.
    bool deployArmed_ = false;
    bool deployed_ = false;
    EntityId playerCardId_ = kInvalidEntityId;
    int playerCol_ = -1;
    int playerRow_ = -1;
    float playerX_ = 0.0f;
    float playerY_ = 0.0f;
    bool usedWeaponsOrGems_ = false;
    int playerTick_ = 0;
    int mainAttackTimer_ = 0;
    int superAttackTimer_ = 0;
    int32_t lastHotkeyCode_ = 0;

    // Active gem persistent state & visuals.
    int holyTimer_ = 0;
    uint64_t holyStartTick_ = 0;
    std::vector<SpriteFx> spriteFx_;
    std::vector<BannerFx> banners_;

    // Internal helpers.
    std::vector<GemRuntime>* SlotGems(const std::string& slot);
    const std::vector<GemRuntime>* SlotGems(const std::string& slot) const;
    const GemRuntime* FindGemIn(const std::vector<GemRuntime>& list, const std::string& id) const;
    GemRuntime* FindGemMutable(std::vector<GemRuntime>& list, const std::string& id);
    void InitGemCooldowns();

    bool AttemptTriggerActiveGem(BattleWorld& world, size_t idx);
    bool ExecuteActiveGem(BattleWorld& world, size_t idx);

    void TickGameplay(BattleWorld& world);
    void TickActiveGemTimers();
    void TickFlameRecoverGem(BattleWorld& world);
    void TickSecondaryGems(BattleWorld& world, const CardBase& player);
    void TickGuardHeal(BattleWorld& world, const CardBase& player);
    void ApplyFieldBuffs(BattleWorld& world, const CardBase& player);
    void TickHolyGem(BattleWorld& world);

    bool MainWeaponHasTarget(const BattleWorld& world, const CardBase& player) const;
    float MainWeaponDamage() const;
    void TickMainWeapon(BattleWorld& world, CardBase& player);
    void FireMainWeapon(BattleWorld& world, const CardBase& player);

    int SuperWeaponCycleFrames() const;
    float SuperWeaponDamage() const;
    void TickSuperWeapon(BattleWorld& world, const CardBase& player);
    void FireSuperWeapon(BattleWorld& world, const CardBase& player);

    void PruneVisuals(const BattleWorld& world);
    void AddSpriteFx(SpriteFx fx);
    void AddBanner(const std::string& gemId, uint64_t now);
    void AddSlowdownVisuals(const BattleWorld& world, int centerCol, int centerRow, uint64_t now);
};

} // namespace fvm
