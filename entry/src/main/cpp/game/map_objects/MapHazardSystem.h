#pragma once

#include "engine/RenderBackend.h"
#include "engine/SpriteAtlasManager.h"
#include "game/core/BattleWorld.h"
#include "game/core/GameDataTypes.h"
#include "game/core/GameEnums.h"

#include <cstdint>
#include <random>
#include <string>
#include <unordered_map>
#include <vector>

namespace fvm {

// Explicit linker anchor ensuring all grid map object behaviors ("lava", "obstacle",
// "wind_tunnel", "mouse_hole", "abyss", "ice_block", "seawater", "platform", "fog",
// "sandstorm", "tornado") are registered in BehaviorRegistry::Instance().
void RegisterAllMapObjects();

// Decoupled 8-chapter battlefield environmental hazard & weather controller
// (ports FVM-Reborn obj_event_manager + chapter grid map objects without touching
// frozen game/core/*.h headers).
class MapHazardSystem {
public:
    MapHazardSystem() = default;

    void ResetForLevel(
        const std::string& mapId,
        const std::string& levelId,
        const LevelConfig& cfg,
        uint32_t seed = 20261215u
    );

    // Advances chapter environmental hazards & weather at 60Hz when world is not paused.
    void Step(BattleWorld& world);

    // Renders grid map objects (lava, obstacles, wind tunnels, mouse holes, platforms,
    // face-cookie totems, volcanic fireballs, desert tornadoes, snowstorms) and
    // atmospheric overlays (fog patches with oil_lamp cutouts, sandstorm veil,
    // floating clouds, undersea bubbles).
    void Render(IRenderBackend* renderer, SpriteAtlasManager* sprites, uint64_t tick,
                float renderAlpha = 1.0f) const;

    // Primary query helpers for UI & headless tests
    int ActiveHazardCount() const;
    bool IsFogActive() const;
    bool IsSandstormActive() const;
    int ActiveSnowstormCount() const;

    // Extended chapter state queries & deterministic test/event hooks
    bool IsUnderseaActive() const { return underseaPressureActive_; }
    int ActiveLavaCount() const;
    int ActiveObstacleCount() const;
    int ActiveWindTunnelCount() const;
    int ActiveMouseHoleCount() const;
    int ActiveTornadoCount() const;
    int ActivePlatformCount() const;
    float GetFogAlphaAt(int col, int row) const;

    const std::string& GetMapId() const { return mapId_; }
    const std::string& GetLevelId() const { return levelId_; }

    void SpawnLavaTile(int col, int row, bool fromInitialObject = false);
    void SpawnObstacle(int col, int row, float hp = 450.0f, bool fromInitialObject = false);
    void SpawnWindTunnel(int col, int row, bool fromInitialObject = false);
    void SpawnMouseHole(int col, int row, bool fromInitialObject = false);
    void SpawnAbyssTile(int col, int row, bool fromInitialObject = false);
    void SpawnIceBlock(int col, int row, bool fromInitialObject = false);
    void SpawnTornado(int startCol, int startRow, float xSpeedPx = -1.2f, float ySpeedPx = 0.0f);
    void SpawnVolcanicFireball(int targetCol, int targetRow);
    void EnableFog(int fogCols = 4, uint32_t rowMask = 0x7Fu);
    void EnableSandstorm(
        float initDelaySec = 0.0f,
        int initCols = 3,
        float advanceIntervalSec = 12.0f,
        float respawnDelaySec = 30.0f
    );
    void EnableSnowstorm(float intervalSec = 5.0f);
    void SpawnSnowstorm(int col, int row);
    void EnableUnderseaPressure(bool enabled = true) { underseaPressureActive_ = enabled; }

private:
    enum class GridTileKind : uint8_t {
        Lava = 0,
        Obstacle,
        WindTunnel,
        MouseHole,
        Abyss,
        IceBlock,
    };

    struct TrackedGridTile {
        GridTileKind kind = GridTileKind::Lava;
        int col = 0;
        int row = 0;
        float x = 0.0f;
        float y = 0.0f;
        float hp = 450.0f;
        float maxHp = 450.0f;
        int timer = 0;
        int state = 0; // 0=idle/appear, 1=active
        bool activeVisual = false;
        bool terrainClaimed = false;
        TerrainType savedTerrain = TerrainType::Normal;
        bool fromInitialObject = false;
        bool alive = true;
        std::vector<EntityId> gustedEnemies;
        std::vector<int> gustFramesLeft;
    };

    struct FogPatch {
        int col = 0;
        int row = 0;
        float homeX = 0.0f;
        float x = 0.0f;
        float y = 0.0f;
        float alpha = 0.92f;
        int lightLevel = 0;
    };

    enum class TornadoState : uint8_t {
        Appear = 0,
        Move,
        Vanish,
    };

    struct TornadoHazard {
        float gridColF = 8.0f;
        float gridRowF = 3.0f;
        float x = 0.0f;
        float y = 0.0f;
        float xSpeedPx = -1.0f;
        float ySpeedPx = 0.0f;
        float alpha = 0.0f;
        int animFrame = 0;
        int animTimer = 0;
        TornadoState state = TornadoState::Appear;
        bool neutralized = false;
        bool alive = true;
        std::unordered_map<EntityId, int> contactFrames;
    };

    struct TornadoSpawnerRule {
        int startCol = 8;
        int startRow = 3;
        float xSpeedPx = -1.0f;
        float ySpeedPx = 0.0f;
        int intervalTicks = 2400;
    };

    enum class SandstormCtrlState : uint8_t {
        Disabled = 0,
        Waiting,
        Active,
        Blown,
    };

    struct SandstormCell {
        int col = 0;
        int row = 0;
        float x = 0.0f;
        float y = 0.0f;
        int state = 0; // 0=appear (0..6), 1=loop (7..21), 2=vanish (22..29)
        int animFrame = 0;
        int animTimer = 0;
        bool alive = true;
    };

    struct VolcanicFireball {
        int targetCol = 4;
        int targetRow = 3;
        float x = 0.0f;
        float y = 0.0f;
        float targetY = 0.0f;
        int state = 0; // 0=rising, 1=falling, 2=impact linger
        int timer = 0;
        bool alive = true;
    };

    struct MovingPlatform {
        std::string spriteName;
        float prevX = 0.0f;
        float prevY = 0.0f;
        bool axisX = true;
        int startCol = 0;
        int startRow = 0;
        int widthCols = 1;
        int lengthRows = 1;
        int moveDistance = 2;
        int currentOffset = 0;
        int moveDirection = 1;
        int boundaryIdleTicks = 480;
        int idleTimer = 0;
        float moveSpeed = 0.005f;
        float moveProgress = 0.0f;
        float x = 0.0f;
        float y = 0.0f;
        float drawOffsetX = 0.0f;
        float drawOffsetY = -35.0f;
        bool moving = false;
        bool initializedOnWorld = false;
    };

    struct DriftingCloud {
        float x = 0.0f;
        float y = 0.0f;
        int row = 0;
        int variant = 0;
        float alpha = 1.0f;
        bool isNight = false;
        bool isHole = false;
        bool isStatic = false;
        bool alive = true;
    };

    struct FaceCookieTotem {
        int col = 5;
        int row = 3;
        float x = 0.0f;
        float y = 0.0f;
        float hp = 1800.0f;
        float maxHp = 1800.0f;
        int timer = 0;
        int state = 0; // 0=appear, 1=idle, 2=siphon, 3=death
        bool isNight = false;
        bool alive = true;
        bool terrainClaimed = false;
        int claimedCol = -1;
        int claimedRow = -1;
        TerrainType savedTerrain = TerrainType::Normal;
    };

    struct SnowstormHazard {
        int col = 0;
        int row = 0;
        float x = 0.0f;
        float y = 0.0f;
        int timer = 0;
        bool alive = true;
    };

    struct TentacleHazard {
        int col = 4;
        int row = 3;
        float x = 0.0f;
        float y = 0.0f;
        int timer = 0;
        int state = 0; // 0=appear, 1=warn, 2=strike, 3=drop
        bool alive = true;
    };

    struct UnderseaVortexPulse {
        int row = 3;
        float x = 1200.0f;
        float y = 540.0f;
        int timer = 0;
        int duration = 90;
        bool alive = true;
    };

    void ConfigureChapterAndLevelRules(const LevelConfig& cfg);
    void InitMovingPlatformsPreset(int platType, bool isNight);
    void InitCloudRows(uint32_t rowMask, bool isNight, bool withStatic, int holeIntervalSec);
    void SpawnSandstormColumn(int col);
    void SpawnInitialSandstormColumns(int count);

    void StepGridTiles(BattleWorld& world);
    void StepVolcanicEvents(BattleWorld& world);
    void StepFog(BattleWorld& world);
    void StepFloatingIsland(BattleWorld& world);
    void StepUndersea(BattleWorld& world);
    void StepExploreCamp(BattleWorld& world);
    void StepDesert(BattleWorld& world);
    void StepSnow(BattleWorld& world);
    void StepPeriodicSpawners(BattleWorld& world);

    int RandRange(int lo, int hi);

    std::string mapId_;
    std::string levelId_;
    std::string normalizedKey_;
    int mapCols_ = 9;
    int mapRows_ = 7;
    LevelTimeFeature timeFeature_ = LevelTimeFeature::Daytime;
    uint64_t hazardTick_ = 0;
    std::mt19937 rng_{20261215u};

    // Grid map objects & void mask
    std::vector<TrackedGridTile> tiles_;
    std::vector<std::vector<bool>> rawVoidMask_;

    // Volcanic / Fog / Mouse-hole state
    std::vector<FogPatch> fogPatches_;
    bool fogBlownAway_ = false;
    int fogBlowTimer_ = 0;
    int mouseHoleSpawnIntervalTicks_ = 0;
    int mouseHoleSpawnAmount_ = 1;
    int volcanicEruptionIntervalTicks_ = 0;
    std::vector<VolcanicFireball> fireballs_;
    int tideTargetWave_ = 0;
    bool tideTriggered_ = false;
    int tentacleIntervalTicks_ = 0;
    std::vector<TentacleHazard> tentacles_;

    // Floating Island state
    std::vector<MovingPlatform> platforms_;
    std::vector<DriftingCloud> clouds_;
    uint32_t cloudRowMask_ = 0;
    bool cloudIsNight_ = false;
    int cloudHoleIntervalTicks_ = 0;
    bool cloudHolePending_ = false;
    int cloudSpawnCounter_ = 0;
    int airCurrentIntervalTicks_ = 0;
    int airCurrentActiveTicks_ = 0;
    int airCurrentRow_ = 0;

    // Undersea Vortex state
    bool underseaPressureActive_ = false;
    std::vector<uint8_t> drowningCellFlags_; // mapRows_ * mapCols_
    int underseaVortexIntervalTicks_ = 0;
    std::vector<UnderseaVortexPulse> vortexPulses_;

    // Explore Camp state
    int faceCookieStartTicks_ = 0;
    int faceCookieIntervalTicks_ = 0;
    int faceCookieAmount_ = 1;
    bool faceCookieNight_ = false;
    std::vector<FaceCookieTotem> faceCookies_;
    int campAmbushIntervalTicks_ = 0;

    // Desert Trip state
    std::vector<TornadoSpawnerRule> tornadoRules_;
    std::vector<TornadoHazard> tornadoes_;
    SandstormCtrlState sandstormState_ = SandstormCtrlState::Disabled;
    int sandstormInitDelayTicks_ = 0;
    int sandstormInitCols_ = 3;
    int sandstormAdvanceIntervalTicks_ = 720;
    int sandstormRespawnDelayTicks_ = 1800;
    int sandstormTimer_ = 0;
    int sandstormLeftCol_ = 9;
    std::vector<SandstormCell> sandstormCells_;

    // Snow Mountain snowstorm state
    std::vector<SnowstormHazard> snowstorms_;
    int snowstormIntervalTicks_ = 0;
    int snowstormTimer_ = 0;
    BattleWorld* lastWorld_ = nullptr;

    // Shared periodic enemy ambush spawners (bat_mouse_spawn / assault_mouse_spawn)
    struct PeriodicEnemyRule {
        std::string enemyId;
        int intervalTicks = 1200;
        int amount = 1;
        bool requireWater = false;
    };
    std::vector<PeriodicEnemyRule> enemySpawnRules_;
};

} // namespace fvm
