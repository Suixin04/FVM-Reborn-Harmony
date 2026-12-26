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
    float GetScrollY() const { return scrollY_; }
    float GetScrollTargetY() const { return scrollTargetY_; }
    bool IsCardEditMenuOpen() const { return cardEditMenuOpen_; }
    bool IsGemEditMenuOpen() const { return gemEditMenuOpen_; }
    size_t GetLabStageCount() const { return labStages_.size(); }
    int GetUiAnimLevel() const;
    float GetPanelAnimProgress() const { return panelAnimProgress_; }
    bool IsClosingAnimating() const { return panelClosing_; }
    float GetCurrentRenderAlpha() const { return animAlpha_; }

    bool IsHighFpsInterpEnabled() const;
    void SetHighFpsInterpChangedCallback(std::function<void(bool)> cb);
    void SetResetSaveSlotCallback(std::function<void()> cb) { resetSaveSlotFn_ = std::move(cb); }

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
        std::string author;
        std::string description;
        std::string rawJson;
        LevelConfig parsedCfg{};
        bool valid = false;
    };

    // Shared UI primitives & GuiStack motion wrappers
    Rect SpriteBounds(const std::string& spriteName, float x, float y, float sx, float sy) const;
    bool DrawSpr(const std::string& spriteName, int frameIndex, float x, float y,
                 float scaleX = 1.0f, float scaleY = 1.0f, float rotationRad = 0.0f,
                 ColorRGBA color = ColorRGBA::White(), float depth = 0.0f,
                 ShaderMode shader = ShaderMode::Normal,
                 float p0 = 0.0f, float p1 = 0.0f, float p2 = 0.0f, float p3 = 0.0f, float p4 = 0.0f);
    bool DrawSprClippedH(const std::string& spriteName, int frameIndex, float x, float y,
                         float scaleX, float scaleY, ColorRGBA color, float depth,
                         float clipLeft, float clipRight);
    bool DrawSprStretched(const std::string& spriteName, int frameIndex, float x, float y, float w, float h,
                          ColorRGBA color = ColorRGBA::White(), float depth = 0.0f,
                          ShaderMode shader = ShaderMode::Normal,
                          float p0 = 0.0f, float p1 = 0.0f, float p2 = 0.0f, float p3 = 0.0f, float p4 = 0.0f);
    void DrawTxtStyled(const std::string& utf8, float x, float y, double fontSizePx, uint32_t argbColor,
                       double maxWidthPx, TextStyleSpec style, float depth,
                       bool centerX = false, bool centerY = false);
    void DrawTxtAligned(const std::string& utf8, float x, float y, double fontSizePx, uint32_t argbColor,
                        double maxWidthPx, TextStyleSpec style, float originX, float originY, float depth);
    void DrawCard(const std::string& cardId, int shape, int star, float cx, float cy,
                  float scale, float depth, bool dimmed = false, bool selected = false, bool hovered = false);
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
    void ResetScrollState();
    void RequestClose();
    bool HandleInteractiveBack();
    void TriggerTabSwitchAnim(int oldTab, int newTab);
    void BeginTabContentAnim();
    void EndTabContentAnim();
    int QueryCardMaxStar(const std::string& cardId) const;
    void RecordCardMaxStar(const std::string& cardId, int star);
    int QueryGemMaxLevel(const std::string& gemId) const;
    void RecordGemMaxLevel(const std::string& gemId, int level);
    void OpenCardEditSubMenu(const std::string& cardId);
    void OpenGemEditSubMenu(const std::string& gemId);
    void DrawPackageStepButtons(float rowY, const InputState& input, float depth);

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
    std::function<void()> resetSaveSlotFn_;

    TownPanelKind activePanel_ = TownPanelKind::None;
    int openAnimTicks_ = 0;

    // GuiStack panel_anim (0.28s open / 0.18s close +260px slide & fade) & tab pg_shift (13 frames, 60px)
    bool panelClosing_ = false;
    float panelAnimElapsed_ = 0.0f;
    float panelAnimProgress_ = 1.0f;
    int tabAnimTick_ = -1;
    int tabAnimDir_ = 1;
    float animShiftX_ = 0.0f;
    float animShiftY_ = 0.0f;
    float animAlpha_ = 1.0f;
    float savedAnimShiftX_ = 0.0f;
    float savedAnimAlpha_ = 1.0f;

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
    int cardEditStar_ = 0;
    int cardEditMaxStar_ = 0;
    int cardEditShape_ = 0;
    int cardEditMaxShape_ = 0;
    int cardEditSkill_ = 0;
    int cardEditMaxSkill_ = 0;
    bool gemEditMenuOpen_ = false;
    int gemEditLevel_ = 0;
    int gemEditMaxLevel_ = 0;
    bool cardAttireMenuOpen_ = false;
    int cardAttireIdx_ = 0;
    int cardAttireFromIdx_ = 0;
    int cardAttireAnimTick_ = -1;
    int cardAttireAnimDir_ = 1;
    std::string cardAttirePendingId_;

    // Shop & CampShop state
    int shopTab_ = 0; // 0=card, 1=weapon+gem, 2=item, 3=card_attire, 4=player_attire
    int shopPage_ = 1;
    bool shopConfirmOpen_ = false;
    bool shopConfirmCamp_ = false;
    std::string shopConfirmGoodId_;

    // Stage 6A Config / Edit / Credits state
    int configTab_ = 0;         // 0=audio, 1=controls, 2=graphics, 3=game
    int configKeybindPage_ = 0; // 0..2 (22 keybinds: Shovel + Card Slots 1..21)
    int waitingKeybindIdx_ = -1; // -1=none, 0=Shovel, 1..21=Card Slots 1..21
    int configAudioDrag_ = 0;   // 0=none, 1=BGM, 2=SFX
    float configBgmBeforeMute_ = 0.85f;
    float configSfxBeforeMute_ = 0.85f;
    int configVolIntroTick_ = -1;
    bool configAnimDrag_ = false;
    bool configAnimDragMoved_ = false;
    float configAnimPressX_ = 0.0f;
    float uiAnimKnobX_ = 879.0f;
    float uiAnimKnobVel_ = 0.0f;
    float uiAnimKnobSpd_ = 0.0f;
    int diffAnimFrom_ = 1;
    int diffAnimTick_ = -1;
    int diffAnimDir_ = 1;

    int editAttireIdx_ = 0;
    int editAttireCount_ = 1;
    int editAttireFromIdx_ = 0;
    int editAttireAnimTick_ = -1;
    int editAttireAnimDir_ = 1;
    std::string editPendingName_;
    std::string editPendingAttireId_;
    bool editResetConfirmOpen_ = false;

    // Craft House state (100% deterministic upstream craft rules)
    int craftTab_ = 0; // 0=Card Star Upgrade, 1=Gem Star Upgrade & Synthesis
    std::string selectedGemId_ = "attack_gem";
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
    int infoPreviewStar_ = 0;
    int infoPreviewShape_ = 0;
    int infoPreviewSkill_ = 0;
    bool infoEditMenuOpen_ = false;
    int infoEditOrigStar_ = 0;
    int infoEditOrigShape_ = 0;
    int infoEditOrigSkill_ = 0;
    std::string infoRewardLevelId_;
    std::vector<std::string> infoRewardLines_;

    // Laboratory state
    std::vector<LabStageEntry> labStages_;
    int selectedLabIdx_ = 0;
};

} // namespace fvm
