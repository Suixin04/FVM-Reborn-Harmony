#pragma once

#include "engine/AudioAssetManager.h"
#include "engine/IFileSystem.h"
#include "engine/RenderBackend.h"
#include "engine/SpriteAtlasManager.h"
#include "engine/TextAtlasCache.h"
#include "engine/UnifiedInput.h"
#include "game/core/DataCatalog.h"
#include "game/core/GameDataTypes.h"
#include "game/systems/ProgressionSystem.h"

#include <array>
#include <cstdint>
#include <functional>
#include <string>
#include <utility>
#include <vector>

namespace fvm {

enum class TownPanelKind : uint8_t {
    None = 0,
    Package,
    Shop,
    CampShop,
    Craft,
    Cookbook,
    Task,
    InfoIsland,
    Laboratory,
    ConfigMenu,
    EditMenu,
    CreditsMenu,
};

// Complete modal UI suite for Delicious Town, Overland Maps, and Ready Room:
// Package (Cards / Weapons & Gems / Materials / Attires), Shop & Camp Shop,
// Craft House (Card Star 0..16 + Shape 0..2 Evolution + Gem Synthesis),
// Cookbook (30 recipes across 3 tiers), Task Board (93 tasks),
// Info Island Encyclopedia (84 cards / 201 enemies+bosses / 69 levels),
// and Laboratory Custom JSON Workshop.
class TownPanelsUI {
public:
    using CardWidgetDrawFn = std::function<void(
        const std::string& cardId,
        int shape,
        int star,
        float cx,
        float cy,
        float scale,
        float depth,
        bool dimmed,
        bool selected,
        bool hovered
    )>;
    using CardSpriteResolveFn = std::function<std::string(const std::string& cardId, int shape)>;
    using ToastFn = std::function<void(const std::string& msg)>;
    using SaveChangedFn = std::function<void()>;
    using LaunchCustomLevelFn = std::function<void(const LevelConfig& cfg, const std::string& title)>;
    using RequestSavePickerFn = std::function<void(const std::string& action)>;
    using SwitchSaveSlotFn = std::function<void(int slot1to5)>;
    using QuerySaveSlotSummaryFn = std::function<std::string(int slot1to5)>;
    using GetActiveSaveSlotFn = std::function<int()>;
    using ConfigChangedFn = std::function<void(int difficulty, bool showPerfHud, bool pauseDim)>;
    using UnlockAllSandboxFn = std::function<void()>;

    void Bind(
        IFileSystem* fs,
        IRenderBackend* renderer,
        SpriteAtlasManager* sprites,
        AudioAssetManager* audio,
        TextAtlasCache* text,
        const DataCatalog* catalog,
        ProgressionSystem* progression,
        SaveData* saveData
    );

    void SetCallbacks(
        CardWidgetDrawFn drawCard,
        CardSpriteResolveFn resolveCardSpr,
        ToastFn toast,
        SaveChangedFn onSaveChanged,
        LaunchCustomLevelFn onLaunchCustom,
        RequestSavePickerFn onSavePicker = {}
    );
    void SetSavePickerRequestCallback(RequestSavePickerFn cb) { savePickerFn_ = std::move(cb); }
    void SetExtendedMenuCallbacks(
        SwitchSaveSlotFn onSwitchSaveSlot = {},
        QuerySaveSlotSummaryFn querySaveSlotSummary = {},
        GetActiveSaveSlotFn getActiveSaveSlot = {},
        ConfigChangedFn onConfigChanged = {},
        UnlockAllSandboxFn onUnlockAllSandbox = {}
    );

    void Open(TownPanelKind kind, const std::string& focusCardId = "");
    void Close();
    // Returns true when a submenu or the main panel was closed; false when already closed.
    bool HandleBack();

    bool IsOpen() const { return activePanel_ != TownPanelKind::None; }
    TownPanelKind GetActivePanel() const { return activePanel_; }

    bool IsHighFpsInterpEnabled() const;
    void SetHighFpsInterpChangedCallback(std::function<void(bool)> cb);

    // Returns true when a town modal is open (consumes frame input).
    bool Tick(const InputState& input, uint64_t appTick);
    void Render(const InputState& lastInput, uint64_t appTick);

private:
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

    struct LabStageEntry {
        std::string id;
        std::string title;
        std::string subtitle;
        std::string rawJson;
        LevelConfig parsedCfg{};
        bool valid = false;
    };

    // Shared UI primitives
    Rect SpriteBounds(const std::string& spriteName, float x, float y, float sx, float sy) const;
    void DrawRoundedPanel(const Rect& r, uint32_t rgba, float radius, float depth);
    void DrawCommonButton(float cx, float cy, float scale, const std::string& label,
                          bool hovered, bool pressed, float depth, double fontSize = 20.0,
                          uint32_t textArgb = 0xFFFFFAEEu);
    void DrawCloseButton(float cx, float cy, float depth, const InputState& input);
    bool HitCloseButton(float cx, float cy, const InputState& input) const;
    void DrawScrollbar(float trackX, float trackTop, float trackH,
                       float scrollY, float maxScrollY, float depth);
    bool HandleScrollArea(const InputState& input, const Rect& area,
                          float trackX, float trackTop, float trackH,
                          float maxScrollY, bool& outSuppressedTap);
    void PlayClick(float vol = 0.80f);
    void NotifySaveChanged();

    // Per-panel logic & rendering
    void TickPackage(const InputState& input);
    void RenderPackage(const InputState& input, uint64_t appTick);

    void TickShop(const InputState& input, bool campMode);
    void RenderShop(const InputState& input, uint64_t appTick, bool campMode);

    void TickCraft(const InputState& input);
    void RenderCraft(const InputState& input, uint64_t appTick);

    void TickCookbook(const InputState& input);
    void RenderCookbook(const InputState& input, uint64_t appTick);

    void TickTask(const InputState& input);
    void RenderTask(const InputState& input, uint64_t appTick);

    void TickInfoIsland(const InputState& input);
    void RenderInfoIsland(const InputState& input, uint64_t appTick);

    void RebuildLabStages();
    bool WriteAndLoadSandboxCustomStage();
    void TickLaboratory(const InputState& input);
    void RenderLaboratory(const InputState& input, uint64_t appTick);

    // Stage 6A original global menus
    void TickConfigMenu(const InputState& input);
    void RenderConfigMenu(const InputState& input, uint64_t appTick);
    void TickEditMenu(const InputState& input);
    void RenderEditMenu(const InputState& input, uint64_t appTick);
    void TickCreditsMenu(const InputState& input);
    void RenderCreditsMenu(const InputState& input, uint64_t appTick);
    void ApplyConfigAudio();
    void NotifyConfigChanged();
    void DrawOptionToggle(float cx, float cy, bool on, const InputState& input, float depth);
    void OpenCardAttireSubMenu();
    void ApplyCardAttireSelection();
    void RefreshInfoIslandRewardCache();
    void RefreshTaskCategoryRedDots();

    std::vector<const ShopGoodDef*> FilteredShopGoods(bool campMode) const;
    std::vector<const CookbookDef*> FilteredCookbooks() const;
    std::vector<const TaskDef*> FilteredTasks() const;
    std::vector<std::string> CardAttireCandidates() const;
    std::vector<std::string> OwnedPlayerAttireCandidates() const;

    IFileSystem* fs_ = nullptr;
    IRenderBackend* renderer_ = nullptr;
    SpriteAtlasManager* sprites_ = nullptr;
    AudioAssetManager* audio_ = nullptr;
    TextAtlasCache* text_ = nullptr;
    const DataCatalog* catalog_ = nullptr;
    ProgressionSystem* progression_ = nullptr;
    SaveData* saveData_ = nullptr;

    CardWidgetDrawFn drawCardFn_;
    CardSpriteResolveFn cardSpriteFn_;
    ToastFn toastFn_;
    SaveChangedFn saveChangedFn_;
    LaunchCustomLevelFn launchCustomFn_;
    RequestSavePickerFn savePickerFn_;
    SwitchSaveSlotFn switchSaveSlotFn_;
    QuerySaveSlotSummaryFn querySaveSlotSummaryFn_;
    GetActiveSaveSlotFn getActiveSaveSlotFn_;
    ConfigChangedFn configChangedFn_;
    std::function<void(bool)> highFpsInterpChangedFn_;
    UnlockAllSandboxFn unlockAllSandboxFn_;

    TownPanelKind activePanel_ = TownPanelKind::None;
    int openAnimTicks_ = 0;

    // Shared scroll / drag state
    float scrollY_ = 0.0f;
    float scrollTargetY_ = 0.0f;
    bool scrollTouchDragging_ = false;
    bool scrollbarDragging_ = false;
    float pointerDownX_ = 0.0f;
    float pointerDownY_ = 0.0f;
    float pointerDownScrollY_ = 0.0f;

    // Package state
    int pkgLeftTab_ = 0;   // 0=Weapons&Gems, 1=PlayerProfile, 2=Attires
    int pkgRightTab_ = 0;  // 0=Cards, 1=Weapons&Gems, 2=Materials
    std::string selectedCardId_ = "small_fire";
    std::string selectedWeaponSlot_ = "main_weapon";
    int selectedGemSocket_ = 0; // 0..2 within selectedWeaponSlot_
    bool cardEditMenuOpen_ = false;
    bool cardAttireMenuOpen_ = false;
    int cardAttireIdx_ = 0;
    std::string cardAttirePendingId_;

    // Shop & CampShop state
    int shopTab_ = 0; // 0=card, 1=weapon+gem, 2=item, 3=card_attire, 4=player_attire
    int shopPage_ = 1;
    bool shopConfirmOpen_ = false;
    bool shopConfirmCamp_ = false;
    std::string shopConfirmGoodId_;

    // Stage 6A Config / Edit / Credits state
    int configTab_ = 0;         // 0=audio, 1=controls, 2=graphics, 3=game
    int configAudioDrag_ = 0;   // 0=none, 1=BGM, 2=SFX
    float configBgmBeforeMute_ = 0.85f;
    float configSfxBeforeMute_ = 0.85f;
    int editAttireIdx_ = 0;
    int editAttireCount_ = 1;

    // Craft House state
    int craftTab_ = 0; // 0=Card Star & Evolution, 1=Gem & Material Synthesis
    std::string selectedGemId_ = "attack_gem";
    int craftCloverTier_ = 0; // 0=none 1.0x, 1..4 clover tier 1.2x/1.4x/1.8x/2.0x
    bool craftInsuranceOn_ = false;
    std::string craftFeedbackMsg_;
    uint32_t craftFeedbackColor_ = 0xFFFFF5E2u;

    // Cookbook state
    int cookbookTier_ = 0; // 0=上等, 1=秘制, 2=极品
    int selectedCookbookIdx_ = 0;

    // Task state
    int taskTab_ = 0; // 0=main_task, 1=side_task, 2=challenge_task
    int selectedTaskIdx_ = 0;
    std::array<bool, 3> taskCatRedDots_{{false, false, false}};

    // Info Island state
    int infoTab_ = 0; // 0=Cards (86), 1=Enemies & Bosses (125), 2=Levels (69)
    int infoSelectedIdx_ = 0;
    int infoPreviewStar_ = 3;
    int infoPreviewShape_ = 0;
    int infoPreviewSkill_ = 0;
    bool infoEditMenuOpen_ = false;
    int infoEditOrigStar_ = 3;
    int infoEditOrigShape_ = 0;
    int infoEditOrigSkill_ = 0;
    std::string infoRewardLevelId_;
    std::vector<std::string> infoRewardLines_;

    // Laboratory state
    std::vector<LabStageEntry> labStages_;
    int selectedLabIdx_ = 0;
};

} // namespace fvm
