#pragma once

#include "engine/AudioAssetManager.h"
#include "engine/IFileSystem.h"
#include "engine/RenderBackend.h"
#include "engine/SpriteAtlasManager.h"
#include "engine/TextAtlasCache.h"
#include "engine/UnifiedInput.h"
#include "game/core/BattleWorld.h"
#include "game/core/DataCatalog.h"
#include "game/core/GameDataTypes.h"
#include "game/core/GameEnums.h"
#include "game/map_objects/MapHazardSystem.h"
#include "game/rooms/TownPanelsUI.h"
#include "game/systems/BattlePlayerSystem.h"
#include "game/systems/ProgressionSystem.h"

#include <array>
#include <cstdint>
#include <functional>
#include <string>
#include <unordered_map>
#include <unordered_set>
#include <utility>
#include <vector>

namespace fvm {

// Complete Phase 4 FVM-Reborn native application driving:
// Delicious Town (6 Town Modals + Laboratory Workshop + Sandbox Showcase Toggle) ->
// 8-Chapter World Map Switcher (157 nodes + Normal/Hard difficulty + Camp Port & Camp Shop) ->
// Magic Tower Cake Paginated 71-Node / 142-Level Climb Room ->
// Scrollable 84-Card Ready Room (Mouse-wheel + Touch-drag + Scrollbar + Shape Switcher) ->
// 9x7 Real-Time Battle (MapHazardSystem + CookbookBonuses + Dual-Mode Tap/Drag HUD) ->
// ProgressionSystem Settlement & Save v1.8 Persistence.
class FvmGameApp {
public:
    FvmGameApp(
        IFileSystem* fs,
        IRenderBackend* renderer,
        SpriteAtlasManager* sprites,
        AudioAssetManager* audio,
        TextAtlasCache* text
    );

    bool Initialize();

    // Called at fixed 60Hz logic ticks
    void Tick(const InputState& input, double currentFps, const std::string& deviceType);

    // Submits full-scene 1920x1080 draw commands to renderer
    void Render();

    // External lifecycle / memory hooks
    void OnBackground();
    void OnLowMemory();
    void SetPaused(bool paused);

    // Stage 7E: 120Hz sub-frame interpolation alpha & config callback bridge.
    void SetRenderAlpha(float alpha);
    float GetRenderAlpha() const { return renderAlpha_; }
    static float LerpSnapAxis(float prev, float curr, float alpha);
    bool IsHighFpsInterpEnabled() const;
    void SetHighFpsInterpChangedCallback(std::function<void(bool)> cb);

    RoomId GetCurrentRoom() const { return room_; }
    const DataCatalog& GetCatalog() const { return catalog_; }
    const BattleWorld& GetBattleWorld() const { return battle_; }
    const SaveData& GetSaveData() const { return saveData_; }
    const ProgressionSystem& GetProgression() const { return progression_; }
    const MapHazardSystem& GetMapHazards() const { return mapHazards_; }
    TownPanelsUI& GetTownPanels() { return townPanels_; }

    const std::string& GetCurrentMapId() const { return currentMapId_; }
    bool IsHardMode() const { return hardMode_; }
    bool IsWorldMapModalOpen() const { return worldMapModalOpen_; }
    const std::vector<std::string>& GetAvailableCardPool() const { return availableCardPool_; }
    const LevelConfig& GetActiveLevelConfig() const { return activeLevelCfg_; }

    // Stage 6B: 5 save slots, battle placement gate and menu state accessors.
    int GetActiveSaveSlot() const { return activeSaveSlot_; }
    void SwitchSaveSlot(int slot1to5);
    std::string QuerySaveSlotSummary(int slot1to5) const;
    uint64_t GetPlayerTotalTimeFrames() const { return playerTotalTimeFrames_; }
    bool IsAwaitingInitialPlayerPlacement() const { return awaitingInitialPlayerPlacement_; }
    bool IsPauseMenuOpen() const { return pauseMenuOpen_; }
    bool IsTowerConfirmOpen() const { return towerConfirmOpen_; }
    bool IsReadyQuitConfirmOpen() const { return readyQuitConfirmOpen_; }

    // Programmatic navigation helpers (also used by headless integration tests)
    void EnterMenu();
    void EnterMap();
    bool SelectMap(const std::string& mapId);
    void SetHardMode(bool hard) { hardMode_ = hard; }
    void SelectLevel(const std::string& levelId);
    void EnterTowerCake();
    void SelectTowerNode(int towerNodeIndex);
    void EnterReadyRoom();
    void LaunchCustomLevel(const LevelConfig& customCfg, const std::string& customTitle);
    bool StartBattle(bool interactivePlayerPlacement = false);
    void UnlockAllSandbox();
    void OpenWorldMapModal() { worldMapModalOpen_ = true; }
    void CloseWorldMapModal() { worldMapModalOpen_ = false; }

    // Stage 3: PC save import/export bridge & battle protagonist system
    void SetSavePickerRequestCallback(std::function<void(const std::string&)> cb);
    bool ImportExternalSaveJson(const std::string& json);
    std::string ExportSaveUpstreamV19Json() const;
    uint64_t GetSaveRevision() const { return saveRevision_; }
    BattlePlayerSystem& GetBattlePlayerSystem() { return playerSys_; }
    const BattlePlayerSystem& GetBattlePlayerSystem() const { return playerSys_; }

    // Stage 5B: system Back/Esc hierarchical navigation stack.
    bool CanConsumeBack() const;
    bool HandleBackNavigation();

private:
    struct ActiveVfx {
        std::string spriteName;
        float x = 0.0f;
        float y = 0.0f;
        float scale = 1.8f;
        int age = 0;
        int duration = 20;
    };

    struct FlyingCardAnim {
        std::string cardId;
        int shape = 0;
        int star = 3;
        int cost = 50;
        float startX = 0.0f;
        float startY = 0.0f;
        float targetX = 0.0f;
        float targetY = 0.0f;
        int age = 0;
        int duration = 15;
        bool toDeck = true;
        int destSlot = -1;
    };

    struct FlyingFlameOrb {
        float startX = 0.0f;
        float startY = 0.0f;
        int value = 25;
        int age = 0;
        int duration = 22;
    };

    struct FloatingLabel {
        std::string text;
        float x = 0.0f;
        float y = 0.0f;
        uint32_t argb = 0xFFFFE57Fu;
        int age = 0;
        int duration = 36;
    };

    struct Rect {
        float x = 0.0f;
        float y = 0.0f;
        float w = 0.0f;
        float h = 0.0f;
        bool Contains(float px, float py) const {
            return px >= x && px <= (x + w) && py >= y && py <= (y + h);
        }
        float CenterX() const { return x + w * 0.5f; }
        float CenterY() const { return y + h * 0.5f; }
    };

    void LoadOrInitSave();
    void InitFreshSave();
    void PersistSave();
    void SyncSettingsFromSave();
    void ApplyConfigChanged(int difficulty, bool showPerfHud, bool pauseDim);
    int ReadActiveSlotMarker() const;
    void WriteActiveSlotMarker() const;
    void RefreshSaveSlotSummaries();
    void RebuildAvailableCardPool();
    void LoadCurrentMapNodes();
    void RefreshTowerSelectionPreview();
    void BuildDefaultDeckForLevel(const LevelConfig& level, int presetMode = 0);
    void CollectLevelEnemyTypes();
    void PrefetchActiveLevelAssets();
    void InjectSnowyPioneerWaves(const std::string& levelNodeId);
    void RefreshTaskTipMode();
    void SnapshotBattleInterpolation();
    void ClearBattleInterpolation();
    void StartCampPortRoute(const std::string& mapId);
    void TryShowIslandNotice();
    bool TickIslandNotice(const InputState& input);
    void RenderIslandNotice();

    std::string CardSpriteName(const std::string& cardId, int shape = 0) const;
    std::string CardSlotFrameSprite(const std::string& cardId) const;
    void QuerySavedCardStarShape(const std::string& cardId, int& outStar, int& outShape, int& outMaxShape) const;

    Rect SpriteBounds(const std::string& spriteName, float x, float y, float scaleX, float scaleY) const;
    void ShowToast(const std::string& msg, int durationFrames = 130);

    // Modal & Dock input helpers
    bool TryHandleTownBottomDockClick(const InputState& input, float anchorX, float anchorY);
    bool TickWorldMapModal(const InputState& input);
    void RenderWorldMapModal();
    bool TickCampPortModal(const InputState& input);
    void RenderCampPortModal();

    // Per-room update & render
    void TickMenu(const InputState& input);
    void TickMap(const InputState& input);
    void TickTowerCake(const InputState& input);
    void TickReady(const InputState& input);
    void TickBattle(const InputState& input);

    void RenderMenu();
    void RenderMap();
    void RenderTowerCake();
    void RenderReady();
    void RenderBattle();

    // Shared authentic UI & card widgets
    void DrawRoundedPanel(const Rect& r, uint32_t rgba, float radius, float depth);
    void DrawCommonButton(float cx, float cy, float scale, const std::string& label,
                          bool hovered, bool pressed, float depth, double fontSize = 22.0,
                          uint32_t textArgb = 0xFFFFFAEEu);
    void DrawPlayerInfoHud(float x, float y, float depth);
    void DrawPlayerHudButtons(float x, float y, float depth);
    bool TickPlayerHudButtons(const InputState& input);
    void DrawLaboratoryEntrance(const InputState& input, float depth, bool allowHover);
    void DrawTownBottomDock(float anchorX, float anchorY, float depth, bool interactiveHint = false);
    void DrawCardWidget(
        const std::string& cardId,
        int shape,
        int star,
        float cx,
        float cy,
        float slotScale,
        float depth,
        bool dimmed = false,
        bool selected = false,
        bool hovered = false,
        bool inBattle = false,
        bool affordable = true,
        int cooldownRemaining = 0,
        int maxCooldown = 0,
        int hotkeyNumber = -1,
        int overrideCost = -1
    );
    void DrawTooltipBox(float anchorX, float anchorY, const std::string& title,
                        const std::string& body, float depth);

    bool TryExecutePlantOrShovel(int col, int row);
    void HarvestFlamesWithVfx(bool collectAll, float nearX, float nearY, float radius);
    void UpdateFlameAutoCollect(const InputState& input);
    void HandleBattleSettlementIfNeeded();
    void UpdateBattleMusic();
    void ExitBattleToOrigin();
    float BattleSlotX(int slotIndex) const;
    float BattleSlotY(int slotIndex) const;
    void GetBattleShovelAnchor(int slotCount, float& outX, float& outY) const;
    void DrawConfirmDialog(float cx, float cy, const std::string& title,
                           const std::string& body, const InputState& input, float depth);

    IFileSystem* fs_ = nullptr;
    IRenderBackend* renderer_ = nullptr;
    SpriteAtlasManager* sprites_ = nullptr;
    AudioAssetManager* audio_ = nullptr;
    TextAtlasCache* text_ = nullptr;

    DataCatalog catalog_;
    ProgressionSystem progression_;
    MapHazardSystem mapHazards_;
    TownPanelsUI townPanels_;
    BattleWorld battle_;
    BattlePlayerSystem playerSys_;
    SaveData saveData_;
    std::string saveFilePath_;
    std::function<void(const std::string&)> savePickerRequestFn_;
    std::function<void(bool)> highFpsInterpChangedFn_;
    uint64_t saveRevision_ = 0;
    int activeSaveSlot_ = 1;
    std::array<std::string, 5> saveSlotSummaries_{};
    uint64_t playerTotalTimeFrames_ = 0;
    bool pauseDimEnabled_ = true;
    std::unordered_set<std::string> shopPurpleCardIds_;
    bool initialized_ = false;

    RoomId room_ = RoomId::Menu;
    uint64_t appTick_ = 0;
    double currentFps_ = 60.0;
    std::string deviceType_ = "unknown";
    int roomFadeTicks_ = 0;
    bool showPerfBadge_ = false;

    // 8-Chapter World Map & Difficulty state
    std::string currentMapId_ = "delicious_island";
    std::vector<MapLevelNode> activeMapNodes_;
    int selectedNodeIdx_ = 0;
    bool hardMode_ = false;
    bool worldMapModalOpen_ = false;
    bool campPortModalOpen_ = false;
    int campPortCloseCountdown_ = 0;
    std::string campPortPendingMapId_;
    bool islandNoticeOpen_ = false;
    std::string islandNoticeKey_;
    int cachedTaskTipMode_ = 0;
    bool returnToTowerCake_ = false;
    bool isCustomLabBattle_ = false;
    MapLevelNode activeBattleNode_{};

    // Magic Tower Cake (71 nodes / 142 Normal+Hard levels across 5 pages)
    std::vector<MapLevelNode> towerNodes_;
    int towerPage_ = 1; // 1..5 (15 nodes per page)
    int towerSelectedIdx_ = 0;
    LevelConfig towerPreviewCfg_{};
    bool towerPreviewValid_ = false;
    std::vector<std::string> towerPreviewEnemies_;

    // Active loaded level for Ready Room & Battle
    LevelConfig activeLevelCfg_{};
    bool levelLoaded_ = false;
    std::vector<std::string> levelEnemyIds_;
    std::vector<std::string> levelBossIds_;

    // Scrollable 84-Card Ready Room deck, scroll, animation & inspector state
    std::vector<std::string> availableCardPool_;
    std::vector<std::string> selectedDeckIds_;
    int deckFirstVisibleSlot_ = 0;
    std::string inspectedCardId_ = "small_fire";
    int activePresetTab_ = 1;
    bool enemyPreviewModalOpen_ = false;
    int readyPreviewPage_ = 0;
    bool readyQuitConfirmOpen_ = false;
    bool towerConfirmOpen_ = false;
    int battleStartAnimTicks_ = 0;
    std::vector<FlyingCardAnim> flyingCards_;

    float readyPoolScrollY_ = 0.0f;
    float prevReadyPoolScrollY_ = 0.0f;
    float readyPoolScrollTargetY_ = 0.0f;
    bool readyPoolTouchDragging_ = false;
    bool readyScrollbarDragging_ = false;
    float readyDragStartX_ = 0.0f;
    float readyDragStartY_ = 0.0f;
    float readyDragStartScrollY_ = 0.0f;

    // Battle interaction & tactile feedback state
    int heldSlotIdx_ = -1;
    bool holdingShovel_ = false;
    bool draggingAction_ = false;
    float pointerDownX_ = 0.0f;
    float pointerDownY_ = 0.0f;
    bool pointerStartedOnSlot_ = false;
    int flameWarningTicks_ = 0;
    int flamePopTicks_ = 0;
    int speedMultiplier_ = 1; // 1 or 2
    bool autoCollectFlame_ = true;
    bool pauseMenuOpen_ = false;
    int pauseConfirmMode_ = 0; // 0=none, 1=quit confirm, 2=restart confirm
    bool awaitingInitialPlayerPlacement_ = false;
    bool settlementHandled_ = false;
    bool wasPlayerDeployed_ = false;
    int settlementTimer_ = 0;
    int settlementStage_ = 0; // 0=win/lose banner, 1=victory detail
    bool lastVictoryFirstClear_ = false;
    std::unordered_map<EntityId, int> flameAgeFrames_;
    std::unordered_map<EntityId, std::pair<float, float>> prevEnemyPos_;
    std::unordered_map<EntityId, std::pair<float, float>> prevBulletPos_;
    std::unordered_map<EntityId, std::pair<float, float>> prevFlamePos_;
    std::unordered_map<int, std::pair<float, float>> prevGuardPos_;
    float renderAlpha_ = 1.0f;
    LevelVictorySummary lastVictorySummary_{};
    int lastMusicPhase_ = 0; // 1=pre, 2=elite, 3=boss
    std::string statusBanner_;
    int statusBannerTimer_ = 0;

    std::vector<ActiveVfx> activeVfx_;
    std::vector<FlyingFlameOrb> flyingFlames_;
    std::vector<FloatingLabel> floatingLabels_;
    std::vector<int> prevSlotCooldowns_;
    std::vector<int> slotReadyFlashTicks_;
    InputState lastInput_{};
};

} // namespace fvm
