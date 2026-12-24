#pragma once

#include "engine/RenderBackend.h"
#include "game/core/EntityBase.h"
#include "game/core/GameDataTypes.h"
#include "game/core/GameEnums.h"

#include <array>
#include <cstdint>
#include <memory>
#include <random>
#include <string>
#include <unordered_map>
#include <vector>

namespace fvm {

struct GridCoord {
    int col = -1;
    int row = -1;
    bool valid = false;
};

struct WorldPos {
    float x = 0.0f;
    float y = 0.0f;
};

struct GridCell {
    TerrainType terrain = TerrainType::Normal;
    // Layered card slots per cell: Base (water plate), Main (food), Overlay (shield), Floating
    std::array<EntityId, 4> cardLayers{kInvalidEntityId, kInvalidEntityId, kInvalidEntityId, kInvalidEntityId};
    bool hasLadder = false;
    bool hasHole = false;
};

struct DroppedFlame {
    EntityId id = kInvalidEntityId;
    float x = 0.0f;
    float y = 0.0f;
    float targetY = 0.0f;
    int value = 25;
    int lifeTimer = 600; // 10s @ 60Hz
    bool collected = false;
};

enum class RowGuardState : uint8_t { Idle = 0, Awake = 1, Attack = 2 };

struct RowGuard {
    int row = 0;
    float x = 631.5f;
    float y = 0.0f;
    bool isCrab = false;
    RowGuardState state = RowGuardState::Idle;
    int timer = 0;
    int attackTimer = 0;
    bool canLoss = true;
    bool alive = true;
    std::string spriteName = "spr_cat";
    float moveSpeed = 4.0f;
    float dirX = 1.0f;
};

// Frozen Phase 2 core battle simulation (runs identically on HarmonyOS & macOS Headless tests)
class BattleWorld {
public:
    BattleWorld();

    void RegisterCardDef(CardDef def);
    void RegisterEnemyDef(EnemyDef def);
    void RegisterBossDef(BossDef def);

    const CardDef* FindCardDef(const std::string& id) const;
    const EnemyDef* FindEnemyDef(const std::string& id) const;
    const BossDef* FindBossDef(const std::string& id) const;

    void InitializeLevel(const LevelConfig& level,
                         const std::vector<CardSlotSelection>& deck,
                         uint32_t rngSeed = 20261215u);

    // Core 60Hz deterministic simulation tick
    void Step();
    void Draw(IRenderBackend& renderer) const;

    // Grid <-> World coordinate conversions matching FVM-Reborn obj_battle
    GridCoord WorldToGrid(float wx, float wy) const;
    WorldPos GridToWorld(int col, int row) const;
    bool IsInsideGrid(int col, int row) const;
    const GridCell* GetCell(int col, int row) const;
    GridCell* GetCellMutable(int col, int row);

    // Gameplay actions (allowed even when paused to match FVM-Reborn v3.1.0!)
    bool CanPlaceCard(const std::string& cardId, int col, int row, int shape = 0) const;
    EntityId PlaceCardFromSlot(size_t slotIndex, int col, int row);
    EntityId SpawnCardDirect(const std::string& cardId, int col, int row, int shape = 0, int star = 0, int skill = 0);
    bool ShovelCell(int col, int row);
    int GetEffectiveSlotCost(size_t slotIndex) const;

    // Row guards (obj_cat: cat/crab), loss counters and battle rules
    void EnableRowGuards(bool enabled, bool forceCrabAllRows = false);
    void SpawnExtraRowGuard(int row, float startX, float moveSpeedSigned, const std::string& spriteOverride = "");
    const std::vector<RowGuard>& GetRowGuards() const { return rowGuards_; }
    bool AreRowGuardsEnabled() const { return rowGuardsEnabled_; }
    int GetCatLossCount() const;
    int GetCardLossCount() const { return cardLossCount_; }
    void AddCardLoss(int delta = 1);
    int DestroyCardsInCellByEnemy(int col, int row, bool excludePlayer = true);
    void ForceDefeat();
    LevelTimeFeature GetTimeFeature() const { return level_.timeFeature; }
    int GetRemainingTimeFrames() const;
    void SetDifficultyHpRatio(float ratio);
    bool SetCellTerrain(int col, int row, TerrainType terrain);

    EntityId SpawnEnemy(const std::string& enemyId, int row, float xOverride = -1.0f, float hpMultiplier = 1.0f);
    EntityId SpawnBullet(const std::string& bulletId, float x, float y, int row, float damage, DamageType type = DamageType::Normal);
    EntityId SpawnMapObject(const std::string& objectId, int col, int row);
    EntityId SpawnFlame(float x, float y, float targetY, int value = 25);
    int CollectFlamesNear(float x, float y, float radius = 64.0f);
    int CollectAllFlames();

    // Queries for behaviors
    CardBase* FindCard(EntityId id);
    EnemyBase* FindEnemy(EntityId id);
    CardBase* FindFrontmostCardInCell(int col, int row);
    EnemyBase* FindNearestEnemyInRow(int row, float fromX, float maxRange, bool includeAir = false);
    std::vector<EnemyBase*> FindEnemiesInRadius(float cx, float cy, float radius);

    // Accessors
    void SetPaused(bool paused) { paused_ = paused; }
    bool IsPaused() const { return paused_; }
    int GetFlame() const { return flame_; }
    void AddFlame(int delta) { flame_ = std::max(0, flame_ + delta); }
    uint64_t GetBattleTick() const { return battleTick_; }
    int GetCurrentWave() const { return currentWave_; }
    int GetTotalWaves() const { return level_.totalWaves; }
    BattleOutcome GetOutcome() const { return outcome_; }
    int GetCols() const { return level_.mapCols; }
    int GetRows() const { return level_.mapRows; }
    const std::vector<CardSlotSelection>& GetSlots() const { return slots_; }
    const std::vector<std::unique_ptr<CardBase>>& GetCards() const { return cards_; }
    const std::vector<std::unique_ptr<EnemyBase>>& GetEnemies() const { return enemies_; }
    const std::vector<std::unique_ptr<BulletBase>>& GetBullets() const { return bullets_; }
    const std::vector<DroppedFlame>& GetFlames() const { return flames_; }

    uint32_t NextRandomU32();
    int NextRandomInt(int minInclusive, int maxInclusive);

private:
    void StepSkyFlames();
    void StepWaveSpawner();
    void StepEntities();
    void StepRowGuards();
    void CleanupDeadEntities();
    void CheckWinLose();

    EntityId AllocId() { return nextEntityId_++; }

    std::unordered_map<std::string, CardDef> cardDefs_;
    std::unordered_map<std::string, EnemyDef> enemyDefs_;
    std::unordered_map<std::string, BossDef> bossDefs_;

    LevelConfig level_{};
    std::vector<std::vector<GridCell>> grid_;
    std::vector<CardSlotSelection> slots_;

    std::vector<std::unique_ptr<CardBase>> cards_;
    std::vector<std::unique_ptr<EnemyBase>> enemies_;
    std::vector<std::unique_ptr<BulletBase>> bullets_;
    std::vector<std::unique_ptr<MapObjectBase>> mapObjects_;
    std::vector<DroppedFlame> flames_;

    EntityId nextEntityId_ = 1;
    bool paused_ = false;
    int flame_ = 50;
    uint64_t battleTick_ = 0;
    int skyFlameTimer_ = 0;

    // Wave state machine
    int currentWave_ = 0;
    size_t currentWaveIdx_ = 0;
    size_t currentSubWaveIdx_ = 0;
    int waveCountdown_ = 0;
    bool allWavesSpawned_ = false;
    BattleOutcome outcome_ = BattleOutcome::InProgress;
    float currentSubwaveTotalHp_ = 0.0f;
    int currentWaveMinFrames_ = 0;
    int currentWaveMaxFrames_ = 0;
    bool currentWaveIsBoss_ = false;
    float hpRatio_ = 0.2f;

    // Row guards & defeat/loss rules
    bool rowGuardsEnabled_ = false;
    std::vector<RowGuard> rowGuards_;
    int initialGuardCount_ = 0;
    int cardLossCount_ = 0;
    int timeLimitFrames_ = 0;

    std::mt19937 rng_;
};

} // namespace fvm
