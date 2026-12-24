#include "game/rooms/TownPanelsUI.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <fcntl.h>
#include <sys/stat.h>
#include <unistd.h>

namespace fvm {

namespace {

constexpr int32_t kKeyEsc = 2070;

// Compact 3x9 Attire grid fits all 26 attires (12 card skins + 14 player outfits).
constexpr int kAttireCols = 3;
constexpr float kAttireStartX = 152.0f;
constexpr float kAttireStartY = 154.0f;
constexpr float kAttireStepX = 256.0f;
constexpr float kAttireStepY = 84.0f;
constexpr float kAttireCellW = 240.0f;
constexpr float kAttireCellH = 76.0f;
constexpr int kInfoIslandRows = 35; // 4 columns x 35 rows = 140 slots

struct LabListLayout {
    float scale;
    float itemW;
    float itemH;
    float startY;
    float stepY;
    int maxItems;
};

LabListLayout GetLabListLayout(size_t count) {
    if (count >= 4) {
        return {1.20f, 342.0f, 135.6f, 175.0f, 146.0f, 4};
    }
    return {1.60f, 456.0f, 180.8f, 175.0f, 190.0f, 3};
}

constexpr float kLabDetailX = 1040.0f;
constexpr float kLabDetailY = 182.0f;
constexpr float kLabDetailScale = 1.32f;

bool WriteTextFilePosix(const std::string& path, const std::string& text) {
    int fd = ::open(path.c_str(), O_WRONLY | O_CREAT | O_TRUNC | O_CLOEXEC, 0644);
    if (fd < 0) return false;
    size_t done = 0;
    while (done < text.size()) {
        ssize_t n = ::write(fd, text.data() + done, text.size() - done);
        if (n <= 0) {
            ::close(fd);
            return false;
        }
        done += static_cast<size_t>(n);
    }
    ::close(fd);
    return true;
}

bool ReadTextFilePosix(const std::string& path, std::string& out) {
    int fd = ::open(path.c_str(), O_RDONLY | O_CLOEXEC);
    if (fd < 0) return false;
    struct stat st {};
    if (::fstat(fd, &st) != 0 || st.st_size <= 0) {
        ::close(fd);
        return false;
    }
    out.resize(static_cast<size_t>(st.st_size));
    size_t done = 0;
    while (done < out.size()) {
        ssize_t n = ::read(fd, &out[done], out.size() - done);
        if (n <= 0) break;
        done += static_cast<size_t>(n);
    }
    ::close(fd);
    out.resize(done);
    return !out.empty();
}

const char* WeaponSlotLabel(const std::string& slot) {
    if (slot == "secondary_weapon") return "副武器";
    if (slot == "super_weapon") return "超级武器";
    return "主武器";
}

const char* TargetFeatureLabel(TargetFeature f) {
    switch (f) {
        case TargetFeature::Water: return "水路";
        case TargetFeature::Air: return "空中";
        case TargetFeature::Underground: return "地下";
        case TargetFeature::Underwater: return "深海";
        default: return "陆地";
    }
}

std::string BuildVolcanicUnderseaCustomJson() {
    return R"({
  "version": "1.1.0",
  "level_name": "工坊试炼：熔岩与深海交响",
  "level_time_feature": "daytime",
  "map_sprite": "spr_pepper_floating_isle_daytime",
  "map_cols": 9,
  "map_rows": 7,
  "starting_flame": 1500,
  "first_wave_delay": 6,
  "total_waves": 3,
  "elite_wave": 2,
  "boss_wave": 3,
  "min_wave_time": 10,
  "map": [
    [{"type":"normal"},{"type":"normal"},{"type":"normal"},{"type":"normal"},{"type":"normal"},{"type":"normal"},{"type":"normal"},{"type":"normal"},{"type":"normal"}],
    [{"type":"normal"},{"type":"normal"},{"type":"normal"},{"type":"normal"},{"type":"normal"},{"type":"normal"},{"type":"normal"},{"type":"normal"},{"type":"normal"}],
    [{"type":"water"},{"type":"water"},{"type":"water"},{"type":"water"},{"type":"water"},{"type":"water"},{"type":"water"},{"type":"water"},{"type":"water"}],
    [{"type":"normal"},{"type":"normal"},{"type":"normal"},{"type":"normal"},{"type":"normal"},{"type":"normal"},{"type":"normal"},{"type":"normal"},{"type":"normal"}],
    [{"type":"water"},{"type":"water"},{"type":"water"},{"type":"water"},{"type":"water"},{"type":"water"},{"type":"water"},{"type":"water"},{"type":"water"}],
    [{"type":"normal"},{"type":"normal"},{"type":"normal"},{"type":"normal"},{"type":"normal"},{"type":"normal"},{"type":"normal"},{"type":"normal"},{"type":"normal"}],
    [{"type":"normal"},{"type":"normal"},{"type":"normal"},{"type":"normal"},{"type":"normal"},{"type":"normal"},{"type":"normal"},{"type":"normal"},{"type":"normal"}]
  ],
  "waves": [
    {"boss_wave": false, "subwaves": [{"enemy_list": [{"type":"normal_mouse","row":0},{"type":"football_fan_mouse","row":3},{"type":"paper_boat_mouse","row":2}]}]},
    {"boss_wave": false, "subwaves": [{"enemy_list": [{"type":"iron_pan_mouse","row":1},{"type":"submarine_mouse","row":4},{"type":"glider_mouse","row":5},{"type":"arson_mouse","row":6}]}]},
    {"boss_wave": true, "boss": "hot_vajra", "subwaves": [{"enemy_list": [{"type":"undersea_diver_mouse","row":2},{"type":"totem_shield_mouse","row":3}]}]}
  ]
})";
}

std::string BuildDesertAllStarCustomJson() {
    return R"({
  "version": "1.1.0",
  "level_name": "工坊试炼：八章全明星大决战",
  "level_time_feature": "sandstorm",
  "map_sprite": "spr_temple",
  "map_cols": 9,
  "map_rows": 7,
  "starting_flame": 2500,
  "first_wave_delay": 5,
  "total_waves": 3,
  "elite_wave": 2,
  "boss_wave": 3,
  "min_wave_time": 10,
  "map": [
    [{"type":"normal"},{"type":"normal"},{"type":"normal"},{"type":"normal"},{"type":"normal"},{"type":"normal"},{"type":"normal"},{"type":"normal"},{"type":"normal"}],
    [{"type":"normal"},{"type":"normal"},{"type":"normal"},{"type":"normal"},{"type":"normal"},{"type":"normal"},{"type":"normal"},{"type":"normal"},{"type":"normal"}],
    [{"type":"normal"},{"type":"normal"},{"type":"normal"},{"type":"normal"},{"type":"normal"},{"type":"normal"},{"type":"normal"},{"type":"normal"},{"type":"normal"}],
    [{"type":"normal"},{"type":"normal"},{"type":"normal"},{"type":"normal"},{"type":"normal"},{"type":"normal"},{"type":"normal"},{"type":"normal"},{"type":"normal"}],
    [{"type":"normal"},{"type":"normal"},{"type":"normal"},{"type":"normal"},{"type":"normal"},{"type":"normal"},{"type":"normal"},{"type":"normal"},{"type":"normal"}],
    [{"type":"normal"},{"type":"normal"},{"type":"normal"},{"type":"normal"},{"type":"normal"},{"type":"normal"},{"type":"normal"},{"type":"normal"},{"type":"normal"}],
    [{"type":"normal"},{"type":"normal"},{"type":"normal"},{"type":"normal"},{"type":"normal"},{"type":"normal"},{"type":"normal"},{"type":"normal"},{"type":"normal"}]
  ],
  "waves": [
    {"boss_wave": false, "subwaves": [{"enemy_list": [{"type":"sandboarding_mouse","row":1},{"type":"explore_mouse","row":3},{"type":"machine_normal_mouse","row":5}]}]},
    {"boss_wave": false, "subwaves": [{"enemy_list": [{"type":"desert_mole","row":0},{"type":"totem_shield_mouse","row":2},{"type":"naruto_mouse","row":4},{"type":"javelin_giant_mouse","row":6}]}]},
    {"boss_wave": true, "boss": "anubis_mouse", "subwaves": [{"enemy_list": [{"type":"tribal_shaman_mouse","row":1},{"type":"desert_witch_mouse","row":5}]}]}
  ]
})";
}

} // namespace

void TownPanelsUI::Bind(
    IFileSystem* fs,
    IRenderBackend* renderer,
    SpriteAtlasManager* sprites,
    AudioAssetManager* audio,
    TextAtlasCache* text,
    const DataCatalog* catalog,
    ProgressionSystem* progression,
    SaveData* saveData
) {
    fs_ = fs;
    renderer_ = renderer;
    sprites_ = sprites;
    audio_ = audio;
    text_ = text;
    catalog_ = catalog;
    progression_ = progression;
    saveData_ = saveData;
}

void TownPanelsUI::SetCallbacks(
    CardWidgetDrawFn drawCard,
    CardSpriteResolveFn resolveCardSpr,
    ToastFn toast,
    SaveChangedFn onSaveChanged,
    LaunchCustomLevelFn onLaunchCustom,
    RequestSavePickerFn onSavePicker
) {
    drawCardFn_ = std::move(drawCard);
    cardSpriteFn_ = std::move(resolveCardSpr);
    toastFn_ = std::move(toast);
    saveChangedFn_ = std::move(onSaveChanged);
    launchCustomFn_ = std::move(onLaunchCustom);
    savePickerFn_ = std::move(onSavePicker);
}

void TownPanelsUI::SetExtendedMenuCallbacks(
    SwitchSaveSlotFn onSwitchSaveSlot,
    QuerySaveSlotSummaryFn querySaveSlotSummary,
    GetActiveSaveSlotFn getActiveSaveSlot,
    ConfigChangedFn onConfigChanged,
    UnlockAllSandboxFn onUnlockAllSandbox
) {
    switchSaveSlotFn_ = std::move(onSwitchSaveSlot);
    querySaveSlotSummaryFn_ = std::move(querySaveSlotSummary);
    getActiveSaveSlotFn_ = std::move(getActiveSaveSlot);
    configChangedFn_ = std::move(onConfigChanged);
    unlockAllSandboxFn_ = std::move(onUnlockAllSandbox);
}

void TownPanelsUI::SetHighFpsInterpChangedCallback(std::function<void(bool)> cb) {
    highFpsInterpChangedFn_ = std::move(cb);
}

bool TownPanelsUI::IsHighFpsInterpEnabled() const {
    if (!saveData_ || !progression_) return true;
    return progression_->IsHighFpsInterpEnabled(*saveData_);
}

void TownPanelsUI::Open(TownPanelKind kind, const std::string& focusCardId) {
    activePanel_ = kind;
    openAnimTicks_ = 12;
    scrollY_ = 0.0f;
    scrollTargetY_ = 0.0f;
    scrollTouchDragging_ = false;
    scrollbarDragging_ = false;
    cardEditMenuOpen_ = false;
    cardAttireMenuOpen_ = false;
    shopConfirmOpen_ = false;
    infoEditMenuOpen_ = false;
    configAudioDrag_ = 0;

    if (!focusCardId.empty()) {
        selectedCardId_ = focusCardId;
    } else if (saveData_ && !saveData_->cards.empty()) {
        bool found = false;
        for (const auto& oc : saveData_->cards) {
            if (oc.id == selectedCardId_) {
                found = true;
                break;
            }
        }
        if (!found) {
            selectedCardId_ = saveData_->cards.front().id;
        }
    }
    if (progression_ && !progression_->GetGems().empty() && selectedGemId_.empty()) {
        selectedGemId_ = progression_->GetGems().front().id;
    }
    if (kind == TownPanelKind::Laboratory) {
        RebuildLabStages();
    }
    if (kind == TownPanelKind::ConfigMenu) {
        ApplyConfigAudio();
    }
    if (kind == TownPanelKind::EditMenu) {
        const auto attires = OwnedPlayerAttireCandidates();
        const std::string eq = (progression_ && saveData_)
                                   ? progression_->GetEquippedPlayerAttire(*saveData_) : "";
        editAttireCount_ = std::max(1, static_cast<int>(attires.size()));
        editAttireIdx_ = 0;
        for (int i = 0; i < static_cast<int>(attires.size()); ++i) {
            if (attires[static_cast<size_t>(i)] == eq) {
                editAttireIdx_ = i;
                break;
            }
        }
    }
    if (kind == TownPanelKind::InfoIsland) {
        infoPreviewSkill_ = std::clamp(saveData_ ? saveData_->maxSkillLevel : 0, 0, 8);
        RefreshInfoIslandRewardCache();
    }
    if (kind == TownPanelKind::Task) {
        RefreshTaskCategoryRedDots();
    }
    if (kind == TownPanelKind::Craft) {
        craftFeedbackMsg_.clear();
        craftFeedbackColor_ = 0xFFFFF5E2u;
    }
}

void TownPanelsUI::Close() {
    activePanel_ = TownPanelKind::None;
    scrollTouchDragging_ = false;
    scrollbarDragging_ = false;
    cardEditMenuOpen_ = false;
    cardAttireMenuOpen_ = false;
    shopConfirmOpen_ = false;
    infoEditMenuOpen_ = false;
    configAudioDrag_ = 0;
}

bool TownPanelsUI::HandleBack() {
    if (activePanel_ == TownPanelKind::None) {
        cardEditMenuOpen_ = false;
        cardAttireMenuOpen_ = false;
        shopConfirmOpen_ = false;
        infoEditMenuOpen_ = false;
        return false;
    }
    if (cardAttireMenuOpen_ || cardEditMenuOpen_) {
        cardAttireMenuOpen_ = false;
        cardEditMenuOpen_ = false;
        return true;
    }
    if (shopConfirmOpen_) {
        shopConfirmOpen_ = false;
        return true;
    }
    if (infoEditMenuOpen_) {
        infoPreviewStar_ = infoEditOrigStar_;
        infoPreviewShape_ = infoEditOrigShape_;
        infoPreviewSkill_ = infoEditOrigSkill_;
        infoEditMenuOpen_ = false;
        return true;
    }
    Close();
    return true;
}

void TownPanelsUI::RefreshInfoIslandRewardCache() {
    infoRewardLevelId_.clear();
    infoRewardLines_.clear();
    if (!progression_) return;
    const auto& order = progression_->GetLevelEncyclopediaOrder();
    if (order.empty()) return;
    const int idx = std::clamp(infoSelectedIdx_, 0, static_cast<int>(order.size()) - 1);
    infoRewardLevelId_ = order[static_cast<size_t>(idx)];
    infoRewardLines_ = progression_->GetInfoIslandLevelRewardLines(infoRewardLevelId_);
}

void TownPanelsUI::RefreshTaskCategoryRedDots() {
    if (progression_ && saveData_) {
        taskCatRedDots_ = progression_->ComputeTaskCategoryRedDots(*saveData_);
    } else {
        taskCatRedDots_ = {{false, false, false}};
    }
}

void TownPanelsUI::ApplyConfigAudio() {
    if (!saveData_ || !progression_) return;
    const float bgm = std::clamp(progression_->GetConfigFloat(*saveData_, "cfg_bgm_vol", 0.85f), 0.0f, 1.0f);
    const float sfx = std::clamp(progression_->GetConfigFloat(*saveData_, "cfg_sfx_vol", 0.85f), 0.0f, 1.0f);
    const bool muted = progression_->GetConfigFlag(*saveData_, "cfg_muted", false);
    if (bgm > 0.01f) configBgmBeforeMute_ = bgm;
    if (sfx > 0.01f) configSfxBeforeMute_ = sfx;
    if (audio_) {
        audio_->SetBgmVolume(bgm);
        audio_->SetSfxVolume(sfx);
        audio_->SetMuted(muted);
    }
}

void TownPanelsUI::NotifyConfigChanged() {
    if (!saveData_ || !progression_) return;
    const int difficulty = progression_->GetGameDifficulty(*saveData_);
    const bool showPerfHud = progression_->GetConfigFlag(*saveData_, "cfg_show_perf", false);
    const bool pauseDim = progression_->GetConfigFlag(*saveData_, "cfg_pause_dim", true);
    if (configChangedFn_) {
        configChangedFn_(difficulty, showPerfHud, pauseDim);
    }
}

void TownPanelsUI::DrawOptionToggle(float cx, float cy, bool on, const InputState& input, float depth) {
    const bool hov = Rect{cx - 32.0f, cy - 32.0f, 64.0f, 64.0f}.Contains(input.mouseX, input.mouseY);
    if (sprites_) {
        sprites_->DrawSprite("spr_option_setting_toggle", on ? 1 : 0, cx, cy,
                             hov ? 1.08f : 1.0f, hov ? 1.08f : 1.0f, 0.0f,
                             ColorRGBA::White(), depth);
    } else {
        DrawRoundedPanel({cx - 28.0f, cy - 16.0f, 56.0f, 32.0f},
                         on ? 0x4CE878FFu : 0x55607080u, 16.0f, depth);
    }
}

void TownPanelsUI::PlayClick(float vol) {
    if (audio_) {
        audio_->PlaySfx("snd_button", vol);
    }
}

void TownPanelsUI::NotifySaveChanged() {
    if (saveChangedFn_) {
        saveChangedFn_();
    }
}

TownPanelsUI::Rect TownPanelsUI::SpriteBounds(const std::string& spriteName, float x, float y, float sx, float sy) const {
    const SpriteMeta* sm = sprites_ ? sprites_->FindSprite(spriteName) : nullptr;
    if (!sm || sm->canvasWidth == 0 || sm->canvasHeight == 0) {
        return {x - 40.0f, y - 40.0f, 80.0f, 80.0f};
    }
    const float ax = std::abs(sx);
    const float ay = std::abs(sy);
    return {
        x - static_cast<float>(sm->originX) * ax,
        y - static_cast<float>(sm->originY) * ay,
        static_cast<float>(sm->canvasWidth) * ax,
        static_cast<float>(sm->canvasHeight) * ay
    };
}

void TownPanelsUI::DrawRoundedPanel(const Rect& r, uint32_t rgba, float radius, float depth) {
    if (!renderer_) return;
    SpriteDrawCmd cmd{};
    cmd.x = r.x;
    cmd.y = r.y;
    cmd.w = r.w;
    cmd.h = r.h;
    cmd.color = ColorRGBA::FromU32(rgba);
    cmd.depth = depth;
    cmd.shader = ShaderMode::ClipRRect;
    cmd.param0 = r.x;
    cmd.param1 = r.y;
    cmd.param2 = r.w;
    cmd.param3 = r.h;
    cmd.param4 = radius;
    renderer_->Submit(cmd);
}

void TownPanelsUI::DrawCommonButton(
    float cx, float cy, float scale, const std::string& label,
    bool hovered, bool pressed, float depth, double fontSize, uint32_t textArgb
) {
    const int frame = pressed ? 2 : (hovered ? 1 : 0);
    const float animS = pressed ? (scale * 0.95f) : (hovered ? (scale * 1.04f) : scale);
    bool drew = sprites_ && sprites_->DrawSprite("spr_common_button", frame, cx, cy,
                                                 animS, animS, 0.0f, ColorRGBA::White(), depth);
    if (!drew) {
        DrawRoundedPanel({cx - 78.0f * animS, cy - 30.0f * animS, 156.0f * animS, 60.0f * animS},
                         hovered ? 0xE89128FFu : 0xCC741AFFu, 14.0f, depth);
    }
    if (text_ && !label.empty()) {
        text_->DrawTextStyled(label, cx, cy + (pressed ? 1.0f : -1.0f), fontSize,
                              textArgb, 146.0 * animS, TextStyleSpec::Button(true),
                              depth - 1.0f, true, true);
    }
}

bool TownPanelsUI::HitCloseButton(float cx, float cy, const InputState& input) const {
    return Rect{cx - 34.0f, cy - 34.0f, 68.0f, 68.0f}.Contains(input.mouseX, input.mouseY);
}

void TownPanelsUI::DrawCloseButton(float cx, float cy, float depth, const InputState& input) {
    const bool hov = HitCloseButton(cx, cy, input);
    const float sc = hov ? 1.60f : 1.48f;
    if (sprites_ && sprites_->DrawSprite("spr_closemenu_btn", hov ? 1 : 0, cx, cy, sc, sc, 0.0f,
                                         ColorRGBA::White(), depth)) {
        return;
    }
    DrawRoundedPanel({cx - 24.0f, cy - 24.0f, 48.0f, 48.0f}, hov ? 0xE04438FFu : 0xB83227FFu, 24.0f, depth);
    if (text_) {
        text_->DrawTextStyled("×", cx, cy, 26.0, 0xFFFFFFFFu, 44.0, TextStyleSpec::Button(true), depth - 1.0f, true, true);
    }
}

void TownPanelsUI::DrawScrollbar(
    float trackX, float trackTop, float trackH,
    float scrollY, float maxScrollY, float depth
) {
    if (maxScrollY <= 1.0f) return;
    DrawRoundedPanel({trackX - 8.0f, trackTop, 16.0f, trackH}, 0x1A110998u, 8.0f, depth);
    const float ratio = std::clamp(scrollY / maxScrollY, 0.0f, 1.0f);
    const float thumbH = 44.0f;
    const float thumbCy = trackTop + thumbH * 0.5f + (trackH - thumbH) * ratio;
    if (!sprites_ || !sprites_->DrawSprite("spr_info_island_scroll_bar", 0, trackX, thumbCy,
                                           1.8f, 1.8f, 0.0f, ColorRGBA::White(), depth - 1.0f)) {
        DrawRoundedPanel({trackX - 7.0f, thumbCy - 21.0f, 14.0f, 42.0f}, 0xE5B45CFFu, 7.0f, depth - 1.0f);
    }
}

bool TownPanelsUI::HandleScrollArea(
    const InputState& input,
    const Rect& area,
    float trackX,
    float trackTop,
    float trackH,
    float maxScrollY,
    bool& outSuppressedTap
) {
    outSuppressedTap = false;
    if (maxScrollY <= 0.5f) {
        scrollY_ = 0.0f;
        scrollTargetY_ = 0.0f;
        scrollTouchDragging_ = false;
        scrollbarDragging_ = false;
        return false;
    }

    scrollTargetY_ = std::clamp(scrollTargetY_, 0.0f, maxScrollY);
    if (std::abs(input.wheelDeltaY) > 0.01f && area.Contains(input.mouseX, input.mouseY)) {
        scrollTargetY_ = std::clamp(scrollTargetY_ - input.wheelDeltaY * 68.0f, 0.0f, maxScrollY);
    }

    const Rect trackHit{trackX - 22.0f, trackTop - 8.0f, 44.0f, trackH + 16.0f};
    if (input.leftPressed) {
        if (trackHit.Contains(input.mouseX, input.mouseY)) {
            scrollbarDragging_ = true;
            const float t = std::clamp((input.mouseY - trackTop) / std::max(1.0f, trackH), 0.0f, 1.0f);
            scrollTargetY_ = scrollY_ = t * maxScrollY;
            outSuppressedTap = true;
            return true;
        }
        if (area.Contains(input.mouseX, input.mouseY)) {
            pointerDownX_ = input.mouseX;
            pointerDownY_ = input.mouseY;
            pointerDownScrollY_ = scrollY_;
            scrollTouchDragging_ = false;
        }
    }

    if (input.leftHeld) {
        if (scrollbarDragging_) {
            const float t = std::clamp((input.mouseY - trackTop) / std::max(1.0f, trackH), 0.0f, 1.0f);
            scrollTargetY_ = scrollY_ = t * maxScrollY;
            outSuppressedTap = true;
            return true;
        }
        if (area.Contains(pointerDownX_, pointerDownY_)) {
            const float dy = input.mouseY - pointerDownY_;
            if (std::abs(dy) > 13.0f) {
                scrollTouchDragging_ = true;
            }
            if (scrollTouchDragging_) {
                scrollTargetY_ = scrollY_ = std::clamp(pointerDownScrollY_ - dy, 0.0f, maxScrollY);
                outSuppressedTap = true;
            }
        }
    }

    if (input.leftReleased) {
        if (scrollbarDragging_ || scrollTouchDragging_) {
            outSuppressedTap = true;
        }
        scrollbarDragging_ = false;
        scrollTouchDragging_ = false;
        pointerDownX_ = -9999.0f;
        pointerDownY_ = -9999.0f;
    }

    scrollY_ += (scrollTargetY_ - scrollY_) * 0.30f;
    if (std::abs(scrollTargetY_ - scrollY_) < 0.4f) {
        scrollY_ = scrollTargetY_;
    }
    return outSuppressedTap;
}

bool TownPanelsUI::Tick(const InputState& input, uint64_t appTick) {
    (void)appTick;
    if (activePanel_ == TownPanelKind::None) return false;
    if (openAnimTicks_ > 0) --openAnimTicks_;

    if (input.rightPressed || input.lastKeyCode == kKeyEsc) {
        PlayClick(0.75f);
        HandleBack();
        return true;
    }

    switch (activePanel_) {
        case TownPanelKind::Package:    TickPackage(input); break;
        case TownPanelKind::Shop:       TickShop(input, false); break;
        case TownPanelKind::CampShop:   TickShop(input, true); break;
        case TownPanelKind::Craft:      TickCraft(input); break;
        case TownPanelKind::Cookbook:   TickCookbook(input); break;
        case TownPanelKind::Task:       TickTask(input); break;
        case TownPanelKind::InfoIsland: TickInfoIsland(input); break;
        case TownPanelKind::Laboratory: TickLaboratory(input); break;
        case TownPanelKind::ConfigMenu: TickConfigMenu(input); break;
        case TownPanelKind::EditMenu:   TickEditMenu(input); break;
        case TownPanelKind::CreditsMenu: TickCreditsMenu(input); break;
        case TownPanelKind::None:       break;
    }
    return true;
}

void TownPanelsUI::Render(const InputState& lastInput, uint64_t appTick) {
    if (activePanel_ == TownPanelKind::None || !renderer_) return;

    // Deep 84% dimmed full-screen modal backdrop cleanly covering underlying HUD & bottom dock
    SpriteDrawCmd veil{};
    veil.x = 0.0f;
    veil.y = 0.0f;
    veil.w = kLogicalWidth;
    veil.h = kLogicalHeight;
    veil.color = {0.02f, 0.02f, 0.03f, 0.84f};
    veil.depth = -310.0f;
    renderer_->Submit(veil);

    switch (activePanel_) {
        case TownPanelKind::Package:    RenderPackage(lastInput, appTick); break;
        case TownPanelKind::Shop:       RenderShop(lastInput, appTick, false); break;
        case TownPanelKind::CampShop:   RenderShop(lastInput, appTick, true); break;
        case TownPanelKind::Craft:      RenderCraft(lastInput, appTick); break;
        case TownPanelKind::Cookbook:   RenderCookbook(lastInput, appTick); break;
        case TownPanelKind::Task:       RenderTask(lastInput, appTick); break;
        case TownPanelKind::InfoIsland: RenderInfoIsland(lastInput, appTick); break;
        case TownPanelKind::Laboratory: RenderLaboratory(lastInput, appTick); break;
        case TownPanelKind::ConfigMenu: RenderConfigMenu(lastInput, appTick); break;
        case TownPanelKind::EditMenu:   RenderEditMenu(lastInput, appTick); break;
        case TownPanelKind::CreditsMenu: RenderCreditsMenu(lastInput, appTick); break;
        case TownPanelKind::None:       break;
    }
}

// ============================================================================
// 1. Package Modal (spr_package_bg_2 + spr_package_bg)
// ============================================================================

std::vector<std::string> TownPanelsUI::CardAttireCandidates() const {
    std::vector<std::string> out;
    if (!progression_ || !saveData_) return out;
    out.push_back("");
    const AttireDef* current = nullptr;
    if (const OwnedCardSave* oc = progression_->FindOwnedCard(*saveData_, selectedCardId_)) {
        if (oc->attireId > 0) current = progression_->FindAttireByNumericId(oc->attireId);
    }
    for (const auto& a : progression_->GetAttires()) {
        if (a.IsPlayerAttire() || a.targetCard != selectedCardId_) continue;
        if (!progression_->IsAttireUnlocked(*saveData_, a.id)) continue;
        out.push_back(a.id);
    }
    if (current && current->targetCard == selectedCardId_) {
        if (std::find(out.begin(), out.end(), current->id) == out.end()) {
            out.push_back(current->id);
        }
    }
    return out;
}

std::vector<std::string> TownPanelsUI::OwnedPlayerAttireCandidates() const {
    std::vector<std::string> out;
    if (!progression_ || !saveData_) return out;
    out.push_back("");
    const std::string eq = progression_->GetEquippedPlayerAttire(*saveData_);
    for (const auto& a : progression_->GetAttires()) {
        if (!a.IsPlayerAttire()) continue;
        if (!progression_->IsAttireUnlocked(*saveData_, a.id)) continue;
        out.push_back(a.id);
    }
    if (!eq.empty() && std::find(out.begin(), out.end(), eq) == out.end()) {
        out.push_back(eq);
    }
    return out;
}

void TownPanelsUI::OpenCardAttireSubMenu() {
    if (!progression_ || !saveData_) return;
    const auto candidates = CardAttireCandidates();
    int equippedNum = 0;
    if (const OwnedCardSave* oc = progression_->FindOwnedCard(*saveData_, selectedCardId_)) {
        equippedNum = oc->attireId;
    }
    cardAttireIdx_ = 0;
    for (int i = 1; i < static_cast<int>(candidates.size()); ++i) {
        const AttireDef* a = progression_->FindAttire(candidates[static_cast<size_t>(i)]);
        if (a && a->numericId == equippedNum) {
            cardAttireIdx_ = i;
            break;
        }
    }
    cardAttirePendingId_ = candidates.empty() ? "" : candidates[static_cast<size_t>(
        std::clamp(cardAttireIdx_, 0, static_cast<int>(candidates.size()) - 1))];
    cardEditMenuOpen_ = false;
    cardAttireMenuOpen_ = true;
}

void TownPanelsUI::ApplyCardAttireSelection() {
    if (!progression_ || !saveData_) return;
    progression_->EquipCardAttire(*saveData_, selectedCardId_, cardAttirePendingId_);
}

void TownPanelsUI::TickPackage(const InputState& input) {
    if (!saveData_ || !catalog_ || !progression_) return;

    // Original obj_card_edit_menu / obj_card_attire_menu submenus.
    if (cardAttireMenuOpen_) {
        if (!input.leftPressed) return;
        const Rect panel{639.0f, 330.0f, 642.0f, 420.0f};
        auto candidates = CardAttireCandidates();
        if (candidates.empty()) candidates.push_back("");
        const Rect leftBtn{784.0f, 502.0f, 72.0f, 76.0f};
        const Rect rightBtn{1064.0f, 502.0f, 72.0f, 76.0f};
        const Rect okBtn{832.0f, 650.0f, 136.0f, 60.0f};
        const Rect closeBtn{1004.0f, 650.0f, 136.0f, 60.0f};
        if (leftBtn.Contains(input.mouseX, input.mouseY)) {
            cardAttireIdx_ = (cardAttireIdx_ - 1 + static_cast<int>(candidates.size())) %
                             static_cast<int>(candidates.size());
            cardAttirePendingId_ = candidates[static_cast<size_t>(cardAttireIdx_)];
            PlayClick();
            return;
        }
        if (rightBtn.Contains(input.mouseX, input.mouseY)) {
            cardAttireIdx_ = (cardAttireIdx_ + 1) % static_cast<int>(candidates.size());
            cardAttirePendingId_ = candidates[static_cast<size_t>(cardAttireIdx_)];
            PlayClick();
            return;
        }
        if (okBtn.Contains(input.mouseX, input.mouseY)) {
            ApplyCardAttireSelection();
            NotifySaveChanged();
            PlayClick(0.90f);
            if (toastFn_) {
                const AttireDef* a = progression_->FindAttire(cardAttirePendingId_);
                toastFn_(cardAttirePendingId_.empty() ? "已卸下卡片时装" : ("已切换卡片时装：" + (a ? a->name : cardAttirePendingId_)));
            }
            cardAttireMenuOpen_ = false;
            return;
        }
        if (closeBtn.Contains(input.mouseX, input.mouseY) || !panel.Contains(input.mouseX, input.mouseY)) {
            PlayClick(0.70f);
            cardAttireMenuOpen_ = false;
            return;
        }
        return;
    }
    if (cardEditMenuOpen_) {
        if (!input.leftPressed) return;
        const Rect panel{639.0f, 330.0f, 642.0f, 420.0f};
        const Rect attireBtn{696.0f, 620.0f, 136.0f, 58.0f};
        const Rect craftBtn{896.0f, 620.0f, 136.0f, 58.0f};
        const Rect infoBtn{1096.0f, 620.0f, 136.0f, 58.0f};
        if (HitCloseButton(1245.0f, 352.0f, input) || !panel.Contains(input.mouseX, input.mouseY)) {
            PlayClick(0.70f);
            cardEditMenuOpen_ = false;
            return;
        }
        if (attireBtn.Contains(input.mouseX, input.mouseY)) {
            PlayClick();
            OpenCardAttireSubMenu();
            return;
        }
        if (craftBtn.Contains(input.mouseX, input.mouseY)) {
            PlayClick();
            cardEditMenuOpen_ = false;
            Open(TownPanelKind::Craft, selectedCardId_);
            return;
        }
        if (infoBtn.Contains(input.mouseX, input.mouseY)) {
            PlayClick();
            if (toastFn_) {
                const CardDef* cd = catalog_->FindCard(selectedCardId_);
                int star = 0, shape = 0, maxShape = 0;
                if (const OwnedCardSave* oc = progression_->FindOwnedCard(*saveData_, selectedCardId_)) {
                    star = oc->star;
                    shape = oc->shape;
                    maxShape = oc->maxShape;
                }
                const CardShapeStats& st = cd ? cd->GetShape(shape) : CardShapeStats{};
                toastFn_((st.name.empty() ? selectedCardId_ : st.name) +
                         " ★" + std::to_string(star) + "星 " + std::to_string(shape) + "转(上限" +
                         std::to_string(maxShape) + "转) " + st.description);
            }
            return;
        }
        return;
    }

    const Rect rightGridArea{985.0f, 138.0f, 765.0f, 650.0f};
    int totalItems = 0;
    int cols = 8;
    float rowStep = 94.0f;
    if (pkgRightTab_ == 0) {
        totalItems = static_cast<int>(catalog_->GetCards().size());
        cols = 8;
        rowStep = 94.0f;
    } else if (pkgRightTab_ == 1) {
        totalItems = static_cast<int>(progression_->GetWeapons().size() + progression_->GetGems().size());
        cols = 2;
        rowStep = 86.0f;
    } else {
        totalItems = static_cast<int>(progression_->GetMaterials().size());
        cols = 3;
        rowStep = 112.0f;
    }
    const int totalRows = (totalItems + cols - 1) / std::max(1, cols);
    const float maxScroll = std::max(0.0f, static_cast<float>(totalRows) * rowStep - rightGridArea.h + 24.0f);
    bool suppressTap = false;
    HandleScrollArea(input, rightGridArea, 1770.0f, 148.0f, 630.0f, maxScroll, suppressTap);

    if (!input.leftPressed || suppressTap) return;

    // Upstream bottom-right close button only.
    if (HitCloseButton(1760.0f, 943.0f, input)) {
        PlayClick();
        Close();
        return;
    }

    // Left panel 3 sub-tabs (y=86)
    const float leftTabXs[3] = {210.0f, 360.0f, 510.0f};
    for (int i = 0; i < 3; ++i) {
        if (Rect{leftTabXs[i] - 70.0f, 56.0f, 140.0f, 60.0f}.Contains(input.mouseX, input.mouseY)) {
            pkgLeftTab_ = i;
            PlayClick();
            return;
        }
    }

    // Right panel 3 sub-tabs (y=86)
    const float rightTabXs[3] = {1080.0f, 1310.0f, 1540.0f};
    for (int i = 0; i < 3; ++i) {
        if (Rect{rightTabXs[i] - 108.0f, 56.0f, 216.0f, 60.0f}.Contains(input.mouseX, input.mouseY)) {
            pkgRightTab_ = i;
            scrollY_ = scrollTargetY_ = 0.0f;
            PlayClick();
            return;
        }
    }

    // Left Tab 0: Select active weapon slot / 3 gem sockets
    if (pkgLeftTab_ == 0) {
        const char* slots[3] = {"main_weapon", "secondary_weapon", "super_weapon"};
        for (int i = 0; i < 3; ++i) {
            const float wy = 200.0f + static_cast<float>(i) * 210.0f;
            // Check gem sockets first so clicking them does not re-select the weapon card.
            for (int j = 0; j < 3; ++j) {
                const float gx = 340.0f + static_cast<float>(j) * 160.0f;
                const float gy = wy + 104.0f;
                if (Rect{gx - 55.0f, gy - 55.0f, 110.0f, 110.0f}.Contains(input.mouseX, input.mouseY)) {
                    const bool sameFocus = (selectedWeaponSlot_ == slots[i] && selectedGemSocket_ == j);
                    selectedWeaponSlot_ = slots[i];
                    selectedGemSocket_ = j;
                    const std::string curGem = progression_->GetEquippedWeaponGemAtSlot(*saveData_, slots[i], j);
                    if (sameFocus && !curGem.empty()) {
                        progression_->EquipWeaponGemAtSlot(*saveData_, slots[i], j, "");
                        NotifySaveChanged();
                        if (toastFn_) toastFn_(std::string("已卸下") + WeaponSlotLabel(slots[i]) +
                                               "宝石槽 #" + std::to_string(j + 1));
                    } else if (toastFn_) {
                        toastFn_(std::string("已选中") + WeaponSlotLabel(slots[i]) +
                                 "宝石槽 #" + std::to_string(j + 1) + "，点击右侧宝石装配");
                    }
                    PlayClick();
                    return;
                }
            }
            if (Rect{140.0f, wy - 50.0f, 770.0f, 170.0f}.Contains(input.mouseX, input.mouseY)) {
                selectedWeaponSlot_ = slots[i];
                pkgRightTab_ = 1;
                scrollY_ = scrollTargetY_ = 0.0f;
                PlayClick();
                if (toastFn_) toastFn_(std::string("已选中【") + WeaponSlotLabel(slots[i]) + "】槽位，点击右侧武器/宝石即可装配");
                return;
            }
        }
    } else if (pkgLeftTab_ == 2) {
        // Attire grid on left panel (compact 3x9 grid showing all 26 attires)
        const auto& attires = progression_->GetAttires();
        for (size_t i = 0; i < attires.size(); ++i) {
            const int c = static_cast<int>(i) % kAttireCols;
            const int r = static_cast<int>(i) / kAttireCols;
            const Rect cell{kAttireStartX + static_cast<float>(c) * kAttireStepX,
                            kAttireStartY + static_cast<float>(r) * kAttireStepY,
                            kAttireCellW, kAttireCellH};
            if (cell.Contains(input.mouseX, input.mouseY)) {
                const auto& ad = attires[i];
                progression_->UnlockAttire(*saveData_, ad.id);
                if (ad.IsPlayerAttire()) {
                    progression_->EquipPlayerAttire(*saveData_, ad.id);
                    if (toastFn_) toastFn_("已穿戴角色时装：" + ad.name);
                } else {
                    progression_->EquipCardAttire(*saveData_, ad.targetCard, ad.id);
                    selectedCardId_ = ad.targetCard;
                    if (toastFn_) toastFn_("已为卡片穿戴专属皮肤：" + ad.name);
                }
                NotifySaveChanged();
                PlayClick();
                return;
            }
        }
    }

    // Right Tab 0: Original card grid shows all catalog cards; locked cards stay gray
    // and reveal their unlock location instead of opening the edit submenu.
    if (pkgRightTab_ == 0) {
        if (rightGridArea.Contains(input.mouseX, input.mouseY)) {
            const auto& allCards = catalog_->GetCards();
            for (size_t i = 0; i < allCards.size(); ++i) {
                const int col = static_cast<int>(i) % 8;
                const int row = static_cast<int>(i) / 8;
                const float cx = 1036.0f + static_cast<float>(col) * 89.0f;
                const float cy = 192.0f + static_cast<float>(row) * 94.0f - scrollY_;
                if (cy < 135.0f || cy > 792.0f) continue;
                if (Rect{cx - 42.0f, cy - 45.0f, 84.0f, 90.0f}.Contains(input.mouseX, input.mouseY)) {
                    const std::string& cid = allCards[i].id;
                    if (progression_->FindOwnedCard(*saveData_, cid) != nullptr) {
                        selectedCardId_ = cid;
                        cardEditMenuOpen_ = true;
                        PlayClick();
                    } else {
                        PlayClick(0.60f);
                        if (toastFn_) {
                            toastFn_("解锁方式：" + progression_->GetCardUnlockLocation(cid));
                        }
                    }
                    return;
                }
            }
        }
    } else if (pkgRightTab_ == 1 && rightGridArea.Contains(input.mouseX, input.mouseY)) {
        const auto& weapons = progression_->GetWeapons();
        const auto& gems = progression_->GetGems();
        const size_t total = weapons.size() + gems.size();
        for (size_t i = 0; i < total; ++i) {
            const int col = static_cast<int>(i) % 2;
            const int row = static_cast<int>(i) / 2;
            const Rect cell{1002.0f + static_cast<float>(col) * 372.0f,
                            154.0f + static_cast<float>(row) * 86.0f - scrollY_,
                            356.0f, 78.0f};
            if (cell.y < 115.0f || cell.y > 785.0f) continue;
            if (cell.Contains(input.mouseX, input.mouseY)) {
                if (i < weapons.size()) {
                    const auto& w = weapons[i];
                    progression_->UnlockWeapon(*saveData_, w.id);
                    progression_->EquipWeapon(*saveData_, w.id);
                    selectedWeaponSlot_ = w.slot;
                    if (toastFn_) toastFn_("已装备武器：" + w.name);
                } else {
                    const auto& g = gems[i - weapons.size()];
                    selectedGemId_ = g.id;
                    progression_->UnlockGem(*saveData_, g.id, std::max(1, progression_->GetGemLevel(*saveData_, g.id)));
                    const int targetSocket = std::clamp(selectedGemSocket_, 0, 2);
                    progression_->EquipWeaponGemAtSlot(*saveData_, g.slot, targetSocket, g.id);
                    selectedWeaponSlot_ = g.slot;
                    selectedGemSocket_ = (targetSocket + 1) % 3;
                    progression_->EquipCardGem(*saveData_, selectedCardId_, g.id);
                    if (toastFn_) {
                        toastFn_("已镶嵌宝石：" + g.name + " → " + WeaponSlotLabel(g.slot) +
                                 " #" + std::to_string(targetSocket + 1));
                    }
                }
                NotifySaveChanged();
                PlayClick();
                return;
            }
        }
    }
}

void TownPanelsUI::RenderPackage(const InputState& input, uint64_t appTick) {
    (void)appTick;
    if (!saveData_ || !catalog_ || !progression_) return;

    if (sprites_) {
        sprites_->DrawSprite("spr_package_bg_2", 0, 530.0f, 540.0f, 0.9f, 0.9f, 0.0f, ColorRGBA::White(), -320.0f);
        sprites_->DrawSprite("spr_package_bg", 0, 1380.0f, 540.0f, 1.8f, 1.8f, 0.0f, ColorRGBA::White(), -320.0f);

        // Left 3 sub-tabs
        const char* leftSprs[3] = {"spr_packageselect_btn_3", "spr_packageselect_btn_4", "spr_packageselect_btn_6"};
        const float leftXs[3] = {210.0f, 360.0f, 510.0f};
        for (int i = 0; i < 3; ++i) {
            sprites_->DrawSprite(leftSprs[i], pkgLeftTab_ == i ? 1 : 0, leftXs[i], 86.0f, 1.8f, 1.8f, 0.0f,
                                 ColorRGBA::White(), -325.0f);
        }

        // Right 3 sub-tabs
        const char* rightSprs[3] = {"spr_packageselect_btn_1", "spr_packageselect_btn_2", "spr_packageselect_btn_5"};
        const float rightXs[3] = {1080.0f, 1310.0f, 1540.0f};
        for (int i = 0; i < 3; ++i) {
            sprites_->DrawSprite(rightSprs[i], pkgRightTab_ == i ? 1 : 0, rightXs[i], 86.0f, 1.8f, 1.8f, 0.0f,
                                 ColorRGBA::White(), -325.0f);
        }
    }

    // ---- Left Panel Content ----
    if (pkgLeftTab_ == 0) {
        const char* slots[3] = {"main_weapon", "secondary_weapon", "super_weapon"};
        for (int i = 0; i < 3; ++i) {
            const float wy = 200.0f + static_cast<float>(i) * 210.0f;
            if (text_) {
                text_->DrawTextAligned(WeaponSlotLabel(slots[i]), 158.0f, wy - 4.0f, 21.0,
                                       0xFFFFE082u, 230.0, TextStyleSpec::Button(false),
                                       0.0f, 0.5f, -328.0f);
            }
            if (sprites_) {
                sprites_->DrawSprite("spr_package_weapon_bg", 0, 210.0f, wy + 42.0f, 1.25f, 1.25f, 0.0f,
                                     ColorRGBA::White(), -326.0f);
            }
            const std::string eqW = progression_->GetEquippedWeaponInSlot(*saveData_, slots[i]);
            const WeaponDef* wdef = progression_->FindWeapon(eqW);
            if (wdef && sprites_) {
                sprites_->DrawSprite(wdef->icon, 0, 210.0f, wy + 42.0f, 1.05f, 1.05f, 0.0f,
                                     ColorRGBA::White(), -328.0f);
            }

            // Gem sockets (all 3 slots per weapon, selected socket highlighted)
            for (int j = 0; j < 3; ++j) {
                const float gx = 340.0f + static_cast<float>(j) * 160.0f;
                const float gy = wy + 104.0f;
                const bool gemFocused = (selectedWeaponSlot_ == slots[i] && selectedGemSocket_ == j);
                if (gemFocused) {
                    DrawRoundedPanel({gx - 52.0f, gy - 52.0f, 104.0f, 104.0f},
                                     0xE6D96A8Cu, 14.0f, -324.0f);
                }
                const std::string eqG = progression_->GetEquippedWeaponGemAtSlot(*saveData_, slots[i], j);
                const GemDef* gdef = progression_->FindGem(eqG);
                if (sprites_) {
                    sprites_->DrawSprite("spr_package_gem_bg", 0, gx, gy, 0.78f, 0.78f, 0.0f,
                                         ColorRGBA::White(), -326.0f);
                    if (gdef) {
                        sprites_->DrawSprite(gdef->icon, 0, gx, gy, 0.74f, 0.74f, 0.0f,
                                             ColorRGBA::White(), -328.0f);
                        const int gemLv = progression_->GetGemLevel(*saveData_, gdef->id);
                        if (gemLv > 0) {
                            sprites_->DrawSprite("spr_star_slot", std::clamp(gemLv - 1, 0, 15),
                                                 gx - 28.0f, gy - 30.0f, 0.66f, 0.66f, 0.0f,
                                                 ColorRGBA::White(), -329.0f);
                        }
                    }
                }
            }
        }

        // Current-star gem stats compact card, strictly kept above panel bottom (y <= 928).
        std::string focusGemId = progression_->GetEquippedWeaponGemAtSlot(*saveData_, selectedWeaponSlot_, selectedGemSocket_);
        if (focusGemId.empty()) focusGemId = selectedGemId_;
        if (const GemDef* fg = progression_->FindGem(focusGemId)) {
            const int gemLv = progression_->GetGemLevel(*saveData_, fg->id);
            const auto statLines = progression_->GetGemStatLines(*saveData_, fg->id, gemLv);
            DrawRoundedPanel({146.0f, 812.0f, 772.0f, 116.0f}, 0x2A1B10E6u, 14.0f, -323.0f);
            if (text_) {
                char gemTitle[128];
                std::snprintf(gemTitle, sizeof(gemTitle), "%s  Lv.%d/%d  ·  当前星级数值",
                              fg->name.c_str(), gemLv, fg->maxLevel);
                text_->DrawTextAligned(gemTitle, 162.0f, 832.0f, 17.5, 0xFFFFE58Au, 740.0,
                                       TextStyleSpec::Button(false), 0.0f, 0.5f, -328.0f);
                for (size_t k = 0; k < statLines.size() && k < 4; ++k) {
                    const float statX = (k % 2 == 0) ? 162.0f : 542.0f;
                    const float statY = 864.0f + static_cast<float>(k / 2) * 32.0f;
                    text_->DrawTextAligned(statLines[k], statX, statY, 15.5, 0xFFF5EFE3u, 372.0,
                                           TextStyleSpec::Body(false), 0.0f, 0.5f, -328.0f);
                }
            }
        }
    } else if (pkgLeftTab_ == 1 && text_) {
        DrawRoundedPanel({146.0f, 152.0f, 766.0f, 770.0f}, 0x23170EDCu, 20.0f, -323.0f);
        if (sprites_) {
            sprites_->DrawSpriteStretched("spr_player_character_icon", 0, 185.0f, 185.0f, 128.0f, 128.0f,
                                          ColorRGBA::White(), -326.0f,
                                          ShaderMode::ClipRRect, 185.0f, 185.0f, 128.0f, 128.0f, 64.0f);
        }
        char profHeader[160];
        std::snprintf(profHeader, sizeof(profHeader), "%s   ·   Lv.%d",
                      progression_->GetPlayerName(*saveData_).c_str(), saveData_->playerLevel);
        text_->DrawTextStyled(profHeader, 342.0f, 202.0f, 27.0, 0xFFFFE484u, 540.0, TextStyleSpec::Title(false), -328.0f);

        char curLine[196];
        std::snprintf(curLine, sizeof(curLine),
                      "经验值：%d / %d\n金币：%d   |   营地币：%d",
                      saveData_->playerExp,
                      ProgressionSystem::ExpRequiredForNextLevel(saveData_->playerLevel),
                      saveData_->gold, saveData_->campCurrency);
        text_->DrawTextStyled(curLine, 342.0f, 248.0f, 20.0, 0xFFF5EFE4u, 540.0, TextStyleSpec::Body(false), -328.0f);

        const CookbookBonuses cb = progression_->ComputeCookbookBonuses(*saveData_);
        char statsBlock[380];
        std::snprintf(statsBlock, sizeof(statsBlock),
                      "已解锁防御卡片：%zu / %zu 张\n"
                      "出战最大卡槽：%d 格\n"
                      "已通关地图节点：%zu 关\n"
                      "已装配食神谱佳肴：%d 道（攻击 ×%.2f · 生命 ×%.2f · 火苗 ×%.2f）\n"
                      "当前角色时装：%s\n"
                      "铲子：%s（回收 %.0f%%）   |   难度：%s",
                      saveData_->cards.size(), catalog_->GetCards().size(),
                      progression_->GetMaxDeckSlots(*saveData_),
                      saveData_->clearedLevels.size(),
                      cb.equippedCount, cb.attackMultiplier, cb.hpMultiplier, cb.flameMultiplier,
                      progression_->GetEquippedPlayerAttire(*saveData_).empty()
                          ? "默认冒险套装"
                          : progression_->GetEquippedPlayerAttire(*saveData_).c_str(),
                      progression_->GetShovelLevelKey(*saveData_).c_str(),
                      progression_->GetShovelFlameRecoveryRatio(*saveData_) * 100.0f,
                      progression_->GetDifficultyName(progression_->GetGameDifficulty(*saveData_)).c_str());
        text_->DrawTextStyled(statsBlock, 188.0f, 360.0f, 21.0, 0xFFEAE3D5u, 690.0, TextStyleSpec::Body(false), -328.0f);
    } else if (pkgLeftTab_ == 2) {
        const auto& attires = progression_->GetAttires();
        const std::string curPlayerAttire = progression_->GetEquippedPlayerAttire(*saveData_);
        for (size_t i = 0; i < attires.size(); ++i) {
            const auto& ad = attires[i];
            const int c = static_cast<int>(i) % kAttireCols;
            const int r = static_cast<int>(i) / kAttireCols;
            const Rect cell{kAttireStartX + static_cast<float>(c) * kAttireStepX,
                            kAttireStartY + static_cast<float>(r) * kAttireStepY,
                            kAttireCellW, kAttireCellH};
            const bool hov = cell.Contains(input.mouseX, input.mouseY);
            bool equipped = (ad.IsPlayerAttire() && curPlayerAttire == ad.id);
            if (!ad.IsPlayerAttire()) {
                if (const OwnedCardSave* oc = progression_->FindOwnedCard(*saveData_, ad.targetCard)) {
                    equipped = (oc->attireId == ad.numericId);
                }
            }
            DrawRoundedPanel(cell, equipped ? 0x4A3318ECu : (hov ? 0x352516E0u : 0x23180FD4u), 12.0f, -324.0f);
            if (sprites_ && !ad.icon.empty()) {
                sprites_->DrawSprite(ad.icon, 0, cell.x + 40.0f, cell.CenterY(), 0.58f, 0.58f, 0.0f,
                                     ColorRGBA::White(), -327.0f);
            }
            if (text_) {
                text_->DrawTextStyled(ad.name, cell.x + 78.0f, cell.y + 12.0f, 16.5,
                                      equipped ? 0xFFFFE27Au : 0xFFFFF6E6u, 156.0, TextStyleSpec::Button(false), -328.0f);
                text_->DrawTextStyled(equipped ? "[已穿戴]" : (ad.IsPlayerAttire() ? "角色时装" : "卡片皮肤"),
                                      cell.x + 78.0f, cell.y + 46.0f, 14.5,
                                      equipped ? 0xFF9EFF82u : 0xFFCFC4B4u, 156.0, TextStyleSpec::Body(false), -328.0f);
            }
        }
    }

    // ---- Right Panel Content ----
    if (pkgRightTab_ == 0) {
        const auto& allCards = catalog_->GetCards();
        const int totalRows = std::max(7, (static_cast<int>(allCards.size()) + 7) / 8);
        std::string lockedHoverId;
        for (int r = 0; r < totalRows; ++r) {
            const float cy = 192.0f + static_cast<float>(r) * 94.0f - scrollY_;
            if (cy < 142.0f || cy > 786.0f) continue;
            for (int c = 0; c < 8; ++c) {
                const float cx = 1036.0f + static_cast<float>(c) * 89.0f;
                if (sprites_) {
                    sprites_->DrawSprite("spr_package_slot_bg", 0, cx, cy, 0.88f, 0.88f, 0.0f,
                                         ColorRGBA::White(), -324.0f);
                }
                const size_t idx = static_cast<size_t>(r * 8 + c);
                if (idx >= allCards.size()) continue;
                const CardDef& cd = allCards[idx];
                const OwnedCardSave* oc = progression_->FindOwnedCard(*saveData_, cd.id);
                const bool owned = (oc != nullptr);
                const bool hov = Rect{cx - 42.0f, cy - 45.0f, 84.0f, 90.0f}.Contains(input.mouseX, input.mouseY);
                if (drawCardFn_) {
                    if (owned) {
                        const bool sel = (cd.id == selectedCardId_);
                        drawCardFn_(cd.id, oc->shape, oc->star, cx, cy, 0.245f, -328.0f, false, sel, hov);
                    } else {
                        drawCardFn_(cd.id, 0, 0, cx, cy, 0.245f, -328.0f, true, false, false);
                        if (hov) lockedHoverId = cd.id;
                    }
                }
            }
        }
        if (!lockedHoverId.empty() && text_ && !cardEditMenuOpen_ && !cardAttireMenuOpen_) {
            const std::string tip = "解锁方式：" + progression_->GetCardUnlockLocation(lockedHoverId);
            float tw = 0.0f, th = 0.0f;
            text_->MeasureText(tip, 19.0, 520.0, TextStyleSpec::Body(false), tw, th);
            const float boxW = tw + 30.0f;
            const float boxH = std::max(46.0f, th + 22.0f);
            const float bx = std::clamp(input.mouseX + 18.0f, 12.0f, kLogicalWidth - boxW - 12.0f);
            const float by = std::clamp(input.mouseY + 18.0f, 12.0f, kLogicalHeight - boxH - 12.0f);
            DrawRoundedPanel({bx, by, boxW, boxH}, 0x2A1B10F2u, 10.0f, -345.0f);
            text_->DrawTextStyled(tip, bx + 15.0f, by + 11.0f, 19.0, 0xFFFFF6E6u, 520.0,
                                  TextStyleSpec::Body(false), -346.0f);
        }
        const float maxScroll = std::max(0.0f, static_cast<float>(totalRows) * 94.0f - 626.0f);
        DrawScrollbar(1770.0f, 148.0f, 630.0f, scrollY_, maxScroll, -330.0f);
    } else if (pkgRightTab_ == 1) {
        const auto& weapons = progression_->GetWeapons();
        const auto& gems = progression_->GetGems();
        const size_t total = weapons.size() + gems.size();
        for (size_t i = 0; i < total; ++i) {
            const int col = static_cast<int>(i) % 2;
            const int row = static_cast<int>(i) / 2;
            const Rect cell{1002.0f + static_cast<float>(col) * 372.0f,
                            154.0f + static_cast<float>(row) * 86.0f - scrollY_,
                            356.0f, 78.0f};
            if (cell.y < 130.0f || cell.y > 790.0f) continue;
            const bool isWeapon = (i < weapons.size());
            const std::string id = isWeapon ? weapons[i].id : gems[i - weapons.size()].id;
            const std::string name = isWeapon ? weapons[i].name : gems[i - weapons.size()].name;
            const std::string icon = isWeapon ? weapons[i].icon : gems[i - weapons.size()].icon;
            const std::string slot = isWeapon ? weapons[i].slot : gems[i - weapons.size()].slot;
            bool gemEquipped = false;
            if (!isWeapon) {
                for (int j = 0; j < 3; ++j) {
                    if (progression_->GetEquippedWeaponGemAtSlot(*saveData_, slot, j) == id) {
                        gemEquipped = true;
                        break;
                    }
                }
            }
            const bool equipped = isWeapon
                ? (progression_->GetEquippedWeaponInSlot(*saveData_, slot) == id)
                : gemEquipped;
            const bool hov = cell.Contains(input.mouseX, input.mouseY);

            DrawRoundedPanel(cell, equipped ? 0x4A3418EEu : (hov ? 0x352516E2u : 0x24180FDAu), 12.0f, -325.0f);
            if (sprites_ && !icon.empty()) {
                sprites_->DrawSprite(icon, 0, cell.x + 42.0f, cell.CenterY(), 0.78f, 0.78f, 0.0f,
                                     ColorRGBA::White(), -328.0f);
            }
            if (text_) {
                text_->DrawTextStyled(name, cell.x + 84.0f, cell.y + 12.0f, 18.5,
                                      equipped ? 0xFFFFE27Au : 0xFFFFF8ECu, 260.0, TextStyleSpec::Button(false), -329.0f);
                text_->DrawTextStyled(equipped ? "已装配（点击更换）" : (std::string(WeaponSlotLabel(slot)) + " · 点击装备"),
                                      cell.x + 84.0f, cell.y + 44.0f, 16.5,
                                      equipped ? 0xFF9EFF82u : 0xFFCFC4B4u, 260.0, TextStyleSpec::Body(false), -329.0f);
            }
        }
        const int totalRows = static_cast<int>((total + 1) / 2);
        DrawScrollbar(1770.0f, 148.0f, 630.0f, scrollY_, std::max(0.0f, static_cast<float>(totalRows) * 86.0f - 626.0f), -330.0f);
    } else {
        const auto& mats = progression_->GetMaterials();
        for (size_t i = 0; i < mats.size(); ++i) {
            const int col = static_cast<int>(i) % 3;
            const int row = static_cast<int>(i) / 3;
            const Rect cell{1002.0f + static_cast<float>(col) * 248.0f,
                            162.0f + static_cast<float>(row) * 118.0f - scrollY_,
                            234.0f, 106.0f};
            if (cell.y < 130.0f || cell.y > 790.0f) continue;
            const auto& m = mats[i];
            const int cnt = progression_->GetMaterialCount(*saveData_, m.id);
            DrawRoundedPanel(cell, 0x261A0FE2u, 14.0f, -325.0f);
            if (sprites_) {
                sprites_->DrawSprite("spr_package_slot_bg", 1, cell.x + 48.0f, cell.CenterY(), 0.78f, 0.78f, 0.0f,
                                     ColorRGBA::White(), -326.0f);
                sprites_->DrawSprite("spr_craft_material", m.iconIndex, cell.x + 48.0f, cell.CenterY(), 0.78f, 0.78f, 0.0f,
                                     ColorRGBA::White(), -328.0f);
            }
            if (text_) {
                text_->DrawTextStyled(m.name, cell.x + 92.0f, cell.y + 18.0f, 18.5, 0xFFFFE58Au, 134.0,
                                      TextStyleSpec::Button(false), -329.0f);
                char cntBuf[48];
                std::snprintf(cntBuf, sizeof(cntBuf), "持有：%d", cnt);
                text_->DrawTextStyled(cntBuf, cell.x + 92.0f, cell.y + 56.0f, 18.0, 0xFFFFFFFFu, 134.0,
                                      TextStyleSpec::HudDigit(false), -329.0f);
            }
        }
    }

    // Gold footer & Close button
    if (text_) {
        char goldStr[64];
        std::snprintf(goldStr, sizeof(goldStr), "%d", saveData_->gold);
        text_->DrawTextAligned(goldStr, 1200.0f, 933.5f, 21.0, 0xFFFFE055u, 200.0,
                               TextStyleSpec::HudDigit(false), 1.0f, 0.5f, -329.0f);
    }
    DrawCloseButton(1760.0f, 943.0f, -335.0f, input);

    // Original obj_card_edit_menu / obj_card_attire_menu submenus.
    if (cardEditMenuOpen_) {
        DrawRoundedPanel({0.0f, 0.0f, kLogicalWidth, kLogicalHeight}, 0x00000080u, 0.0f, -400.0f);
        if (sprites_) {
            sprites_->DrawSprite("spr_pause_menu", 0, 960.0f, 540.0f, 1.8f, 1.8f, 0.0f,
                                 ColorRGBA::White(), -410.0f);
        }
        const OwnedCardSave* oc = progression_->FindOwnedCard(*saveData_, selectedCardId_);
        const int star = oc ? oc->star : 0;
        const int shape = oc ? oc->shape : 0;
        int skillCap = std::clamp(saveData_->maxSkillLevel, 0, 8);
        auto sandboxIt = saveData_->settings.find("showcase_sandbox");
        if (sandboxIt != saveData_->settings.end() && sandboxIt->second) skillCap = 8;
        const int skill = std::clamp(oc ? oc->skill : 0, 0, skillCap);
        if (drawCardFn_) {
            drawCardFn_(selectedCardId_, shape, star, 790.0f, 520.0f, 0.34f, -418.0f, false, true, true);
        }
        if (text_) {
            text_->DrawTextStyled("卡片信息编辑", 960.0f, 378.0f, 30.0, 0xFFFFF6E6u,
                                  420.0, TextStyleSpec::Title(true), -415.0f, true, true);
            const CardDef* cd = catalog_->FindCard(selectedCardId_);
            const std::string nm = (cd && !cd->GetShape(shape).name.empty())
                ? cd->GetShape(shape).name : selectedCardId_;
            char info[256];
            std::snprintf(info, sizeof(info), "%s\n星级：%d / 16    转职：%d / 2\n技能等级：Lv.%d / %d",
                          nm.c_str(), star, shape, skill, skillCap);
            text_->DrawTextStyled(info, 960.0f, 520.0f, 21.0, 0xFFFFF5E2u,
                                  560.0, TextStyleSpec::Body(false), -418.0f);
        }
        DrawCommonButton(764.0f, 649.0f, 0.85f, "卡片时装",
                         Rect{696.0f, 620.0f, 136.0f, 58.0f}.Contains(input.mouseX, input.mouseY),
                         false, -420.0f, 19.0);
        DrawCommonButton(964.0f, 649.0f, 0.85f, "前往强化",
                         Rect{896.0f, 620.0f, 136.0f, 58.0f}.Contains(input.mouseX, input.mouseY),
                         false, -420.0f, 19.0);
        DrawCommonButton(1164.0f, 649.0f, 0.85f, "查看详情",
                         Rect{1096.0f, 620.0f, 136.0f, 58.0f}.Contains(input.mouseX, input.mouseY),
                         false, -420.0f, 19.0);
        DrawCloseButton(1245.0f, 352.0f, -421.0f, input);
    } else if (cardAttireMenuOpen_) {
        DrawRoundedPanel({0.0f, 0.0f, kLogicalWidth, kLogicalHeight}, 0x00000080u, 0.0f, -400.0f);
        if (sprites_) {
            sprites_->DrawSprite("spr_card_attire_menu", 0, 960.0f, 540.0f, 1.8f, 1.8f, 0.0f,
                                 ColorRGBA::White(), -410.0f);
            sprites_->DrawSprite("spr_tower_cake_page_btn", 0, 820.0f, 540.0f, 0.9f, 0.9f, 0.0f,
                                 ColorRGBA::White(), -420.0f);
            sprites_->DrawSprite("spr_tower_cake_page_btn", 1, 1100.0f, 540.0f, -0.9f, 0.9f, 0.0f,
                                 ColorRGBA::White(), -420.0f);
        }
        const AttireDef* a = progression_->FindAttire(cardAttirePendingId_);
        const OwnedCardSave* oc = progression_->FindOwnedCard(*saveData_, selectedCardId_);
        const int shape = oc ? oc->shape : 0;
        const int star = oc ? oc->star : 0;
        if (drawCardFn_) {
            drawCardFn_(selectedCardId_, shape, star, 860.0f, 510.0f, 0.22f, -418.0f, false, true, true);
        }
        if (a && sprites_ && !a->icon.empty()) {
            sprites_->DrawSprite(a->icon, 0, 1030.0f, 510.0f, 0.9f, 0.9f, 0.0f,
                                 ColorRGBA::White(), -418.0f);
        }
        if (text_) {
            text_->DrawTextStyled("卡片时装选择", 960.0f, 380.0f, 30.0, 0xFFFFF6E6u,
                                  420.0, TextStyleSpec::Title(true), -415.0f, true, true);
            text_->DrawTextStyled(a ? a->name : "无", 960.0f, 600.0f, 22.0, 0xFFFFF5E2u,
                                  380.0, TextStyleSpec::Button(true), -418.0f, true, true);
        }
        DrawCommonButton(900.0f, 680.0f, 0.85f, "确认",
                         Rect{832.0f, 650.0f, 136.0f, 60.0f}.Contains(input.mouseX, input.mouseY),
                         false, -420.0f, 19.0);
        DrawCommonButton(1072.0f, 680.0f, 0.85f, "关闭",
                         Rect{1004.0f, 650.0f, 136.0f, 60.0f}.Contains(input.mouseX, input.mouseY),
                         false, -420.0f, 19.0);
    }
}

// ============================================================================
// 2. Shop & Camp Shop Modal (spr_shop_bg / spr_camp_shop_bg)
// ============================================================================

std::vector<const ShopGoodDef*> TownPanelsUI::FilteredShopGoods(bool campMode) const {
    std::vector<const ShopGoodDef*> out;
    if (!progression_) return out;
    for (const auto& g : progression_->GetShopGoods()) {
        if (campMode) {
            if (g.IsCampShopItem()) out.push_back(&g);
            continue;
        }
        if (g.IsCampShopItem()) continue;
        if (shopTab_ == 0 && g.type == "card") out.push_back(&g);
        else if (shopTab_ == 1 && (g.type == "weapon" || g.type == "gem")) out.push_back(&g);
        else if (shopTab_ == 2 && g.type == "item") out.push_back(&g);
        else if (shopTab_ == 3 && g.type == "card_attire") out.push_back(&g);
        else if (shopTab_ == 4 && g.type == "player_attire") out.push_back(&g);
    }
    return out;
}

void TownPanelsUI::TickShop(const InputState& input, bool campMode) {
    if (!saveData_ || !progression_ || !catalog_) return;

    const auto goods = FilteredShopGoods(campMode);
    const int perPage = campMode ? 12 : 16;
    const int maxPage = std::max(1, (static_cast<int>(goods.size()) + perPage - 1) / perPage);
    shopPage_ = std::clamp(shopPage_, 1, maxPage);

    auto completePurchase = [&](const ShopGoodDef* g) {
        if (!g) return;
        if (progression_->BuyShopItem(*saveData_, g->id)) {
            NotifySaveChanged();
            PlayClick(0.90f);
            if (toastFn_) toastFn_("购买成功：" + g->displayName + "！");
        } else {
            PlayClick(0.60f);
            if (toastFn_) {
                toastFn_(g->IsCampShopItem()
                             ? "营地货币不足（可通过探险营地或沙盒解锁获取）！"
                             : "金币不足！");
            }
        }
    };

    // Original buy confirmation modal blocks all underlying shop input.
    if (shopConfirmOpen_) {
        if (!input.leftPressed) return;
        const ShopGoodDef* g = progression_->FindShopGood(shopConfirmGoodId_);
        if (shopConfirmCamp_) {
            const Rect confirmR{838.0f, 613.0f, 244.0f, 94.0f};
            const Rect closeR{1215.0f, 300.0f, 80.0f, 80.0f};
            const Rect panel{598.0f, 278.0f, 724.0f, 524.0f};
            if (confirmR.Contains(input.mouseX, input.mouseY)) {
                completePurchase(g);
                shopConfirmOpen_ = false;
                return;
            }
            if (closeR.Contains(input.mouseX, input.mouseY) || !panel.Contains(input.mouseX, input.mouseY)) {
                PlayClick(0.70f);
                shopConfirmOpen_ = false;
                return;
            }
        } else {
            const Rect okR{814.0f, 576.0f, 132.0f, 68.0f};
            const Rect cancelR{974.0f, 576.0f, 132.0f, 68.0f};
            const Rect panel{715.0f, 391.0f, 490.0f, 297.0f};
            if (okR.Contains(input.mouseX, input.mouseY)) {
                completePurchase(g);
                shopConfirmOpen_ = false;
                return;
            }
            if (cancelR.Contains(input.mouseX, input.mouseY) || !panel.Contains(input.mouseX, input.mouseY)) {
                PlayClick(0.70f);
                shopConfirmOpen_ = false;
                return;
            }
        }
        return;
    }

    if (std::abs(input.wheelDeltaY) > 0.1f) {
        shopPage_ = std::clamp(shopPage_ + (input.wheelDeltaY < 0.0f ? 1 : -1), 1, maxPage);
    }

    if (!input.leftPressed) return;

    if (HitCloseButton(1758.0f, 118.0f, input)) {
        PlayClick();
        Close();
        return;
    }

    // Toggle between Town Shop and Camp Shop
    if (Rect{1430.0f, 150.0f, 210.0f, 52.0f}.Contains(input.mouseX, input.mouseY)) {
        activePanel_ = campMode ? TownPanelKind::Shop : TownPanelKind::CampShop;
        shopPage_ = 1;
        PlayClick();
        return;
    }

    if (!campMode) {
        for (int i = 0; i < 5; ++i) {
            const float tx = 217.0f + static_cast<float>(i) * 183.0f;
            if (Rect{tx - 88.0f, 148.0f, 176.0f, 58.0f}.Contains(input.mouseX, input.mouseY)) {
                shopTab_ = i;
                shopPage_ = 1;
                PlayClick();
                return;
            }
        }
        if (Rect{1210.0f, 946.0f, 70.0f, 60.0f}.Contains(input.mouseX, input.mouseY)) {
            shopPage_ = std::max(1, shopPage_ - 1);
            PlayClick();
            return;
        }
        if (Rect{1410.0f, 946.0f, 70.0f, 60.0f}.Contains(input.mouseX, input.mouseY)) {
            shopPage_ = std::min(maxPage, shopPage_ + 1);
            PlayClick();
            return;
        }
    } else {
        if (Rect{795.0f, 938.0f, 72.0f, 60.0f}.Contains(input.mouseX, input.mouseY)) {
            shopPage_ = std::max(1, shopPage_ - 1);
            PlayClick();
            return;
        }
        if (Rect{1055.0f, 938.0f, 72.0f, 60.0f}.Contains(input.mouseX, input.mouseY)) {
            shopPage_ = std::min(maxPage, shopPage_ + 1);
            PlayClick();
            return;
        }
    }

    // Buy clicks on goods cells
    const int rows = campMode ? 3 : 4;
    for (int r = 0; r < rows; ++r) {
        for (int c = 0; c < 4; ++c) {
            const int idx = (shopPage_ - 1) * perPage + r * 4 + c;
            if (idx >= static_cast<int>(goods.size())) continue;
            const ShopGoodDef* g = goods[static_cast<size_t>(idx)];
            const float cx = campMode ? (370.0f + static_cast<float>(c) * 380.0f)
                                      : (342.0f + static_cast<float>(c) * 411.0f);
            const float cy = campMode ? (410.0f + static_cast<float>(r) * 190.0f)
                                      : (350.0f + static_cast<float>(r) * 165.0f);
            if (Rect{cx - 190.0f, cy - 76.0f, 380.0f, 152.0f}.Contains(input.mouseX, input.mouseY)) {
                if (progression_->IsShopItemSoldOut(*saveData_, g->id)) {
                    if (toastFn_) toastFn_("该商品已解锁/售罄！");
                    PlayClick(0.65f);
                } else {
                    shopConfirmOpen_ = true;
                    shopConfirmCamp_ = campMode;
                    shopConfirmGoodId_ = g->id;
                    PlayClick();
                }
                return;
            }
        }
    }
}

void TownPanelsUI::RenderShop(const InputState& input, uint64_t appTick, bool campMode) {
    (void)appTick;
    if (!saveData_ || !progression_ || !catalog_) return;

    const auto goods = FilteredShopGoods(campMode);
    const int perPage = campMode ? 12 : 16;
    const int maxPage = std::max(1, (static_cast<int>(goods.size()) + perPage - 1) / perPage);

    if (!campMode) {
        if (sprites_) {
            sprites_->DrawSprite("spr_shop_bg", 0, 960.0f, 540.0f, 0.9f, 0.9f, 0.0f, ColorRGBA::White(), -320.0f);
            sprites_->DrawSprite("spr_shop_bg_2", 0, 960.0f, 598.0f, 1.8f, 1.8f, 0.0f, ColorRGBA::White(), -322.0f);
            const char* tabSprs[5] = {
                "spr_shop_select_btn_1", "spr_shop_select_btn_2", "spr_shop_select_btn_3",
                "spr_shop_select_btn_4", "spr_shop_select_btn_5"
            };
            for (int i = 0; i < 5; ++i) {
                sprites_->DrawSprite(tabSprs[i], shopTab_ == i ? 1 : 0,
                                     217.0f + static_cast<float>(i) * 183.0f, 177.0f,
                                     1.8f, 1.8f, 0.0f, ColorRGBA::White(), -325.0f);
            }
            sprites_->DrawSprite("spr_shop_page_btn", 0, 1245.0f, 975.0f, 1.8f, 1.8f, 0.0f, ColorRGBA::White(), -325.0f);
            sprites_->DrawSprite("spr_shop_page_btn", 1, 1445.0f, 975.0f, -1.8f, 1.8f, 0.0f, ColorRGBA::White(), -325.0f);
        }
        if (text_) {
            char goldBuf[64], pageBuf[32];
            std::snprintf(goldBuf, sizeof(goldBuf), "%d", saveData_->gold);
            std::snprintf(pageBuf, sizeof(pageBuf), "%d / %d", shopPage_, maxPage);
            text_->DrawTextAligned(goldBuf, 476.0f, 976.0f, 21.0, 0xFFFFE055u, 180.0,
                                   TextStyleSpec::HudDigit(false), 1.0f, 0.5f, -328.0f);
            text_->DrawTextStyled(pageBuf, 1345.0f, 975.0f, 22.0, 0xFFFFFFFFu, 140.0,
                                  TextStyleSpec::HudDigit(true), -328.0f, true, true);
        }
    } else {
        if (sprites_) {
            sprites_->DrawSprite("spr_camp_shop_bg", 0, 960.0f, 540.0f, 0.88f, 0.88f, 0.0f, ColorRGBA::White(), -320.0f);
            sprites_->DrawSprite("spr_camp_shop_coin_display", 0, 1180.0f, 248.0f, 1.8f, 1.8f, 0.0f, ColorRGBA::White(), -325.0f);
            sprites_->DrawSprite("spr_camp_shop_coin_display", 0, 1510.0f, 248.0f, 1.8f, 1.8f, 0.0f, ColorRGBA::White(), -325.0f);
            sprites_->DrawSprite("spr_craft_material", 13, 1070.0f, 248.0f, 0.75f, 0.75f, 0.0f, ColorRGBA::White(), -326.0f);
            sprites_->DrawSprite("spr_craft_material", 14, 1400.0f, 248.0f, 0.75f, 0.75f, 0.0f, ColorRGBA::White(), -326.0f);
            sprites_->DrawSprite("spr_camp_shop_prev_btn", 0, 830.0f, 968.0f, 1.6f, 1.6f, 0.0f, ColorRGBA::White(), -325.0f);
            sprites_->DrawSprite("spr_camp_shop_page_bg", 0, 960.0f, 968.0f, 1.8f, 1.8f, 0.0f, ColorRGBA::White(), -325.0f);
            sprites_->DrawSprite("spr_camp_shop_next_btn", 0, 1090.0f, 968.0f, 1.6f, 1.6f, 0.0f, ColorRGBA::White(), -325.0f);
        }
        if (text_) {
            const int lessCoin = progression_->GetMaterialCount(*saveData_, "less_camp_coin") + saveData_->campCurrency;
            const int campCoin = progression_->GetMaterialCount(*saveData_, "camp_coin");
            char c1[32], c2[32], pg[32];
            std::snprintf(c1, sizeof(c1), "%d", lessCoin);
            std::snprintf(c2, sizeof(c2), "%d", campCoin);
            std::snprintf(pg, sizeof(pg), "%d / %d", shopPage_, maxPage);
            text_->DrawTextStyled(c1, 1200.0f, 248.0f, 22.0, 0xFFFFFFFFu, 180.0, TextStyleSpec::HudDigit(true), -328.0f, true, true);
            text_->DrawTextStyled(c2, 1530.0f, 248.0f, 22.0, 0xFFFFE266u, 180.0, TextStyleSpec::HudDigit(true), -328.0f, true, true);
            text_->DrawTextStyled(pg, 960.0f, 968.0f, 21.0, 0xFF2B1A0Au, 130.0, TextStyleSpec::InkOnLight(true), -328.0f, true, true);
        }
    }

    // Switch Shop <-> CampShop button (original spr_shop_change_btn_1 / _2)
    const Rect swBtn{1430.0f, 150.0f, 210.0f, 52.0f};
    const bool swHov = swBtn.Contains(input.mouseX, input.mouseY);
    if (sprites_) {
        sprites_->DrawSprite(campMode ? "spr_shop_change_btn_2" : "spr_shop_change_btn_1",
                             swHov ? 1 : 0, swBtn.CenterX(), swBtn.CenterY(), 1.85f, 1.85f,
                             0.0f, ColorRGBA::White(), -326.0f);
    } else {
        DrawCommonButton(swBtn.CenterX(), swBtn.CenterY(), 1.05f,
                         campMode ? "返回美味商城" : "前往营地商店",
                         swHov, false, -326.0f, 18.0);
    }

    // Goods Grid
    const int rows = campMode ? 3 : 4;
    for (int r = 0; r < rows; ++r) {
        for (int c = 0; c < 4; ++c) {
            const float cx = campMode ? (370.0f + static_cast<float>(c) * 380.0f)
                                      : (342.0f + static_cast<float>(c) * 411.0f);
            const float cy = campMode ? (410.0f + static_cast<float>(r) * 190.0f)
                                      : (350.0f + static_cast<float>(r) * 165.0f);
            if (sprites_) {
                sprites_->DrawSprite(campMode ? "spr_camp_shop_goods_bg" : "spr_shop_goods_bg",
                                     0, cx, cy, 1.8f, 1.8f, 0.0f, ColorRGBA::White(), -324.0f);
            }
            const int idx = (shopPage_ - 1) * perPage + r * 4 + c;
            if (idx >= static_cast<int>(goods.size())) continue;
            const ShopGoodDef* g = goods[static_cast<size_t>(idx)];
            const bool soldOut = progression_->IsShopItemSoldOut(*saveData_, g->id);
            const bool hov = Rect{cx - 190.0f, cy - 76.0f, 380.0f, 152.0f}.Contains(input.mouseX, input.mouseY);

            // Render item icon on left of card
            const float iconX = cx - (campMode ? 105.0f : 122.0f);
            if ((g->type == "card" || g->type == "camp") && drawCardFn_ && catalog_->FindCard(g->unlockItemId)) {
                drawCardFn_(g->unlockItemId, std::max(0, g->targetShape), 3, iconX, cy, 0.28f, -327.0f, soldOut, false, hov);
            } else if (sprites_) {
                std::string iconSpr = g->sprite;
                int iconFrame = 0;
                if (iconSpr.empty()) {
                    if (const WeaponDef* wd = progression_->FindWeapon(g->unlockItemId)) iconSpr = wd->icon;
                    else if (const GemDef* gd = progression_->FindGem(g->unlockItemId)) iconSpr = gd->icon;
                    else if (const AttireDef* ad = progression_->FindAttire(g->unlockItemId)) iconSpr = ad->icon;
                    else if (const MaterialDef* md = progression_->FindMaterial(g->unlockItemId)) {
                        iconSpr = "spr_craft_material";
                        iconFrame = md->iconIndex;
                    }
                }
                if (!iconSpr.empty()) {
                    sprites_->DrawSprite(iconSpr, iconFrame, iconX, cy, 0.92f, 0.92f, 0.0f, ColorRGBA::White(), -327.0f);
                }
            }

            // Name, price & buy button
            if (text_) {
                char priceBuf[64];
                if (campMode) {
                    std::snprintf(priceBuf, sizeof(priceBuf), "%s %d",
                                  g->coinType == "camp_coin" ? "营地金币" : "补给币", g->cost);
                    text_->DrawTextStyled(g->displayName, cx - 36.0f, cy - 56.0f, 19.5,
                                          0xFF3E2610u, 215.0, TextStyleSpec::CleanInk(false, 700), -328.0f);
                    text_->DrawTextStyled(priceBuf, cx - 36.0f, cy - 16.0f, 18.0,
                                          0xFF8A4B0Eu, 215.0, TextStyleSpec::CleanInk(false, 700), -328.0f);
                } else {
                    std::snprintf(priceBuf, sizeof(priceBuf), "金币 %d", g->cost);
                    text_->DrawTextAligned(g->displayName, cx + 77.0f, cy - 47.5f, 18.5,
                                           0xFF3E2610u, 212.0, TextStyleSpec::CleanInk(true, 700),
                                           0.5f, 0.5f, -328.0f);
                    text_->DrawTextAligned(priceBuf, cx + 77.0f, cy + 1.0f, 18.0,
                                           0xFFFFE066u, 212.0, TextStyleSpec::Body(false),
                                           0.5f, 0.5f, -328.0f);
                }
            }

            if (soldOut) {
                if (campMode && sprites_) {
                    sprites_->DrawSprite("spr_camp_shop_sold_out", 0, cx + 45.0f, cy + 20.0f, 1.15f, 1.15f, 0.0f,
                                         ColorRGBA::White(), -329.0f);
                } else if (sprites_) {
                    sprites_->DrawSprite("spr_sold_out", 0, cx, cy, 1.8f, 1.8f, 0.0f,
                                         ColorRGBA::White(), -329.0f);
                } else if (text_) {
                    text_->DrawTextStyled("已拥有", cx, cy, 20.0, 0xFFD8CFC2u,
                                          140.0, TextStyleSpec::Button(true), -329.0f, true, true);
                }
            } else {
                const float bx = cx + (campMode ? 55.0f : 77.0f);
                const float by = cy + (campMode ? 44.0f : 48.0f);
                if (sprites_) {
                    sprites_->DrawSprite(campMode ? "spr_camp_shop_buy_btn" : "spr_shop_buy_btn",
                                         hov ? 1 : 0, bx, by, 1.75f, 1.75f, 0.0f, ColorRGBA::White(), -328.0f);
                }
            }
        }
    }

    DrawCloseButton(1758.0f, 118.0f, -335.0f, input);

    // Original obj_shop_buy_confirm / obj_camp_shop_buy_confirm modals.
    if (shopConfirmOpen_) {
        const ShopGoodDef* g = progression_->FindShopGood(shopConfirmGoodId_);
        DrawRoundedPanel({0.0f, 0.0f, kLogicalWidth, kLogicalHeight}, 0x00000080u, 0.0f, -400.0f);
        if (shopConfirmCamp_) {
            if (sprites_) {
                sprites_->DrawSprite("spr_camp_shop_buy_confirm_menu", 0, 960.0f, 540.0f, 1.8f, 1.8f,
                                     0.0f, ColorRGBA::White(), -410.0f);
            }
            if (text_ && g) {
                text_->DrawTextStyled("确定购买" + g->displayName + "吗？", 960.0f, 450.0f, 26.0,
                                      0xFF1A0E04u, 600.0, TextStyleSpec::CleanInk(true, 800), -415.0f, true, true);
                text_->DrawTextStyled("消耗货币", 720.0f, 530.0f, 22.0, 0xFF2B1A0Au, 160.0,
                                      TextStyleSpec::CleanInk(false, 700), -415.0f);
            }
            const int coinIcon = (g && g->coinType == "camp_coin") ? 14 : 13;
            if (sprites_) {
                sprites_->DrawSprite("spr_craft_material", coinIcon, 890.0f, 530.0f, 0.9f, 0.9f,
                                     0.0f, ColorRGBA::White(), -415.0f);
                sprites_->DrawSprite("spr_camp_shop_coin_display", 0, 1040.0f, 530.0f, 1.8f, 1.8f,
                                     0.0f, ColorRGBA::White(), -415.0f);
            }
            if (text_ && g) {
                text_->DrawTextStyled(std::to_string(g->cost), 990.0f, 530.0f, 24.0, 0xFFFFE266u, 130.0,
                                      TextStyleSpec::HudDigit(true), -417.0f, true, true);
            }
            if (sprites_) {
                const bool okHov = Rect{838.0f, 613.0f, 244.0f, 94.0f}.Contains(input.mouseX, input.mouseY);
                const bool closeHov = Rect{1215.0f, 300.0f, 80.0f, 80.0f}.Contains(input.mouseX, input.mouseY);
                sprites_->DrawSprite("spr_camp_shop_buy_confirm_btn", okHov ? 1 : 0,
                                     960.0f, 660.0f, 1.8f, 1.8f, 0.0f, ColorRGBA::White(), -420.0f);
                sprites_->DrawSprite("spr_camp_shop_buy_confirm_close_btn", closeHov ? 1 : 0,
                                     1255.0f, 340.0f, 1.8f, 1.8f, 0.0f, ColorRGBA::White(), -420.0f);
            }
        } else {
            if (sprites_) {
                sprites_->DrawSprite("spr_battle_escape_menu", 0, 960.0f, 540.0f, 1.5f, 1.5f,
                                     0.0f, ColorRGBA::White(), -410.0f);
            }
            if (text_ && g) {
                text_->DrawTextStyled("购买确认", 960.0f, 430.0f, 28.0, 0xFFFFF6E6u,
                                      400.0, TextStyleSpec::Title(true), -415.0f, true, true);
                text_->DrawTextStyled("确定购买" + g->displayName + "吗？", 960.0f, 518.0f, 23.0,
                                      0xFFFFF5E2u, 440.0, TextStyleSpec::Button(true), -415.0f, true, true);
                char priceLine[96];
                std::snprintf(priceLine, sizeof(priceLine), "价格：%d 金币", g->cost);
                text_->DrawTextStyled(priceLine, 960.0f, 554.0f, 20.0, 0xFFFFE066u, 360.0,
                                      TextStyleSpec::Body(true), -415.0f, true, true);
                if (g->type == "card_attire") {
                    text_->DrawTextStyled("你需要在背包中切换卡片时装。", 960.0f, 580.0f, 16.5,
                                          0xFFFFE066u, 440.0, TextStyleSpec::Body(true), -415.0f, true, true);
                } else if (g->type == "player_attire") {
                    text_->DrawTextStyled("在左上角的编辑菜单中切换角色时装。", 960.0f, 580.0f, 16.5,
                                          0xFFFFE066u, 460.0, TextStyleSpec::Body(true), -415.0f, true, true);
                }
            }
            DrawCommonButton(880.0f, 616.0f, 0.75f, "确定",
                             Rect{814.0f, 582.0f, 132.0f, 68.0f}.Contains(input.mouseX, input.mouseY),
                             false, -420.0f, 19.0);
            DrawCommonButton(1040.0f, 616.0f, 0.75f, "取消",
                             Rect{974.0f, 582.0f, 132.0f, 68.0f}.Contains(input.mouseX, input.mouseY),
                             false, -420.0f, 19.0);
        }
    }
}

// ============================================================================
// 3. Craft House Modal (spr_craft_bg_* — Star Upgrade 0..16, Shape 0..2, Gems)
// ============================================================================

void TownPanelsUI::TickCraft(const InputState& input) {
    if (!saveData_ || !catalog_ || !progression_) return;

    const Rect rightGrid{1096.0f, 120.0f, 650.0f, 760.0f};
    const int itemCount = (craftTab_ == 0)
        ? static_cast<int>(saveData_->cards.size())
        : static_cast<int>(progression_->GetGems().size());
    const int cols = (craftTab_ == 0) ? 7 : 3;
    const float stepY = (craftTab_ == 0) ? 96.0f : 124.0f;
    const int totalRows = (itemCount + cols - 1) / cols;
    const float maxScroll = std::max(0.0f, static_cast<float>(totalRows) * stepY - rightGrid.h + 28.0f);
    bool suppressTap = false;
    HandleScrollArea(input, rightGrid, 1762.0f, 130.0f, 740.0f, maxScroll, suppressTap);

    if (!input.leftPressed || suppressTap) return;

    if (HitCloseButton(1745.0f, 78.0f, input)) {
        PlayClick();
        Close();
        return;
    }

    // Mode tabs on left edge: Card Craft (299, 490) vs Gem Craft (299, 640)
    if (Rect{245.0f, 410.0f, 108.0f, 156.0f}.Contains(input.mouseX, input.mouseY)) {
        craftTab_ = 0;
        scrollY_ = scrollTargetY_ = 0.0f;
        PlayClick();
        return;
    }
    if (Rect{245.0f, 568.0f, 108.0f, 156.0f}.Contains(input.mouseX, input.mouseY)) {
        craftTab_ = 1;
        scrollY_ = scrollTargetY_ = 0.0f;
        PlayClick();
        return;
    }

    if (craftTab_ == 0) {
        // 4399 clover tier selector: 0 = none (1.0x), 1..4 = clover_1..4.
        for (int i = 0; i < 5; ++i) {
            const Rect tierBtn{360.0f + static_cast<float>(i) * 108.0f, 567.0f, 104.0f, 54.0f};
            if (tierBtn.Contains(input.mouseX, input.mouseY)) {
                craftCloverTier_ = i;
                craftFeedbackMsg_.clear();
                PlayClick();
                return;
            }
        }

        // Star-protection insurance toggle.
        if (Rect{352.0f, 646.0f, 590.0f, 64.0f}.Contains(input.mouseX, input.mouseY)) {
            craftInsuranceOn_ = !craftInsuranceOn_;
            craftFeedbackMsg_.clear();
            PlayClick();
            return;
        }

        // 4399 Star Upgrade Confirm Button at (655, 758)
        if (Rect{520.0f, 720.0f, 270.0f, 76.0f}.Contains(input.mouseX, input.mouseY)) {
            CardCraft4399Result res{};
            const bool success = progression_->Attempt4399CardStarCraft(
                *saveData_, selectedCardId_, *catalog_, craftCloverTier_,
                craftInsuranceOn_, -1, &res);
            if (!res.attempted) {
                PlayClick(0.60f);
                std::string msg;
                const OwnedCardSave* oc = progression_->FindOwnedCard(*saveData_, selectedCardId_);
                if (!oc) msg = "请先在背包中解锁该卡片";
                else if (oc->star >= ProgressionSystem::kMaxCardStarLevel) msg = "该卡片已达最高 16 星神品！";
                else msg = "金币、香料或四叶草不足，无法强化！";
                craftFeedbackMsg_ = msg;
                craftFeedbackColor_ = 0xFFFF9A7Au;
                if (toastFn_) toastFn_(msg);
                return;
            }
            NotifySaveChanged();
            std::string msg;
            if (success) {
                PlayClick(0.95f);
                msg = "强化成功！★ " + std::to_string(res.previousStar) + " → ★ " +
                      std::to_string(res.newStar) + " 星";
                craftFeedbackColor_ = 0xFF9EFF82u;
            } else if (res.starProtected) {
                PlayClick(0.68f);
                msg = "强化失败，保级保险生效：保持 ★ " + std::to_string(res.newStar) + " 星";
                craftFeedbackColor_ = 0xFFFFE266u;
            } else if (res.starDropped) {
                PlayClick(0.55f);
                msg = "强化失败，星级下降：★ " + std::to_string(res.previousStar) + " → ★ " +
                      std::to_string(res.newStar);
                craftFeedbackColor_ = 0xFFFF8A6Au;
            } else {
                PlayClick(0.60f);
                msg = "强化失败，保持 ★ " + std::to_string(res.newStar) + " 星";
                craftFeedbackColor_ = 0xFFFFB56Au;
            }
            craftFeedbackMsg_ = msg;
            if (toastFn_) toastFn_(msg);
            return;
        }

        // Right card selection grid
        if (rightGrid.Contains(input.mouseX, input.mouseY)) {
            for (size_t i = 0; i < saveData_->cards.size(); ++i) {
                const int col = static_cast<int>(i) % 7;
                const int row = static_cast<int>(i) / 7;
                const float cx = 1140.0f + static_cast<float>(col) * 84.0f;
                const float cy = 168.0f + static_cast<float>(row) * 96.0f - scrollY_;
                if (cy < 120.0f || cy > 880.0f) continue;
                if (Rect{cx - 40.0f, cy - 45.0f, 80.0f, 90.0f}.Contains(input.mouseX, input.mouseY)) {
                    selectedCardId_ = saveData_->cards[i].id;
                    PlayClick();
                    return;
                }
            }
        }
    } else {
        // Gem upgrade / synthesis button at (655, 760)
        if (Rect{520.0f, 720.0f, 270.0f, 76.0f}.Contains(input.mouseX, input.mouseY)) {
            if (progression_->UpgradeGem(*saveData_, selectedGemId_, false)) {
                NotifySaveChanged();
                PlayClick(0.95f);
                if (toastFn_) {
                    toastFn_("宝石强化成功！当前等级：Lv." +
                             std::to_string(progression_->GetGemLevel(*saveData_, selectedGemId_)));
                }
            } else {
                PlayClick(0.60f);
                if (toastFn_) toastFn_("宝石已满级或金币不足！");
            }
            return;
        }

        const auto& gems = progression_->GetGems();
        if (rightGrid.Contains(input.mouseX, input.mouseY)) {
            for (size_t i = 0; i < gems.size(); ++i) {
                const int col = static_cast<int>(i) % 3;
                const int row = static_cast<int>(i) / 3;
                const Rect cell{1112.0f + static_cast<float>(col) * 206.0f,
                                142.0f + static_cast<float>(row) * 124.0f - scrollY_,
                                192.0f, 110.0f};
                if (cell.y < 110.0f || cell.y > 875.0f) continue;
                if (cell.Contains(input.mouseX, input.mouseY)) {
                    selectedGemId_ = gems[i].id;
                    PlayClick();
                    return;
                }
            }
        }
    }
}

void TownPanelsUI::RenderCraft(const InputState& input, uint64_t appTick) {
    (void)appTick;
    if (!saveData_ || !catalog_ || !progression_) return;

    if (sprites_) {
        sprites_->DrawSprite("spr_craft_bg_base", 0, 960.0f, 540.0f, 0.9f, 0.9f, 0.0f, ColorRGBA::White(), -320.0f);
        sprites_->DrawSprite("spr_craft_bg_left", 0, 960.0f, 540.0f, 0.9f, 0.9f, 0.0f, ColorRGBA::White(), -321.0f);
        sprites_->DrawSprite("spr_craft_bg_right", 0, 960.0f, 540.0f, 0.9f, 0.9f, 0.0f, ColorRGBA::White(), -321.0f);
        sprites_->DrawSprite("spr_craft_bg_bar", 0, 960.0f, 540.0f, 0.9f, 0.9f, 0.0f, ColorRGBA::White(), -321.0f);

        // Mode tabs (Card vs Gem)
        sprites_->DrawSprite("spr_craft_select_btn", craftTab_ == 0 ? 1 : 0, 299.0f, 490.0f, 1.8f, 1.8f, 0.0f, ColorRGBA::White(), -325.0f);
        sprites_->DrawSprite("spr_craft_card_text", craftTab_ == 0 ? 1 : 0, 299.0f, 490.0f, 1.6f, 1.6f, 0.0f, ColorRGBA::White(), -326.0f);
        sprites_->DrawSprite("spr_craft_select_btn", craftTab_ == 1 ? 1 : 0, 299.0f, 640.0f, 1.8f, 1.8f, 0.0f, ColorRGBA::White(), -325.0f);
        sprites_->DrawSprite("spr_craft_gem_text", craftTab_ == 1 ? 1 : 0, 299.0f, 640.0f, 1.6f, 1.6f, 0.0f, ColorRGBA::White(), -326.0f);

        sprites_->DrawSprite("spr_craft_gold_require_bg", 0, 915.0f, 840.0f, 1.8f, 1.8f, 0.0f, ColorRGBA::White(), -324.0f);

        // Bottom 10 material slots
        const auto& mats = progression_->GetMaterials();
        for (int i = 0; i < 10; ++i) {
            const float mx = 208.0f + static_cast<float>(i) * 84.0f;
            const float my = 994.0f;
            sprites_->DrawSprite("spr_package_slot_bg", 1, mx, my, 0.9f, 0.9f, 0.0f, ColorRGBA::White(), -324.0f);
            if (i < static_cast<int>(mats.size())) {
                const auto& m = mats[static_cast<size_t>(i)];
                sprites_->DrawSprite("spr_craft_material", m.iconIndex, mx, my, 0.85f, 0.85f, 0.0f, ColorRGBA::White(), -326.0f);
                if (text_) {
                    char mb[24];
                    std::snprintf(mb, sizeof(mb), "%d", progression_->GetMaterialCount(*saveData_, m.id));
                    text_->DrawTextStyled(mb, mx + 22.0f, my + 28.0f, 16.5, 0xFFFFFFFFu, 72.0,
                                          TextStyleSpec::HudDigit(true), -328.0f, true, true);
                }
            }
        }
    }

    if (text_) {
        char gStr[64];
        std::snprintf(gStr, sizeof(gStr), "%d", saveData_->gold);
        text_->DrawTextAligned(gStr, 1718.0f, 1015.0f, 22.0, 0xFFFFE055u, 220.0,
                               TextStyleSpec::HudDigit(false), 1.0f, 0.5f, -328.0f);
    }

    if (craftTab_ == 0) {
        // Left Card Upgrade & Evolution Altar
        const CardDef* cdef = catalog_->FindCard(selectedCardId_);
        const OwnedCardSave* oc = progression_->FindOwnedCard(*saveData_, selectedCardId_);
        const int curStar = oc ? oc->star : 0;
        const int curShape = oc ? oc->shape : 0;

        // Original upstream three-slot altar: spr_craft_slot_bg + 2x spr_craft_material_bg + spr_craft_slot_text.
        if (sprites_ && cdef) {
            sprites_->DrawSprite("spr_craft_material_bg", 0, 505.0f, 330.0f, 1.8f, 1.8f, 0.0f, ColorRGBA::White(), -325.0f);
            sprites_->DrawSprite("spr_craft_material_bg", 0, 805.0f, 330.0f, 1.8f, 1.8f, 0.0f, ColorRGBA::White(), -325.0f);
            sprites_->DrawSprite("spr_craft_slot_bg", 0, 655.0f, 465.0f, 1.8f, 1.8f, 0.0f, ColorRGBA::White(), -325.0f);
            sprites_->DrawSprite("spr_craft_slot_text", 1, 505.0f, 330.0f, 1.8f, 1.8f, 0.0f, ColorRGBA::White(), -329.0f);
            sprites_->DrawSprite("spr_craft_slot_text", 2, 805.0f, 330.0f, 1.8f, 1.8f, 0.0f, ColorRGBA::White(), -329.0f);
            sprites_->DrawSprite("spr_craft_slot_text", 0, 655.0f, 465.0f, 1.8f, 1.8f, 0.0f, ColorRGBA::White(), -329.0f);
        }
        if (cdef && drawCardFn_) {
            drawCardFn_(selectedCardId_, curShape, curStar, 655.0f, 462.0f, 0.30f, -328.0f, false, true, true);
        }
        if (cdef) {
            const int nextStar = std::min(ProgressionSystem::kMaxCardStarLevel, curStar + 1);
            const CardCraftRule* rule = progression_->GetCardUpgradeRule(nextStar);
            if (rule && sprites_) {
                if (const MaterialDef* md = progression_->FindMaterial(rule->spicesRequire)) {
                    sprites_->DrawSprite("spr_craft_material", md->iconIndex, 505.0f, 330.0f, 0.85f, 0.85f,
                                         0.0f, ColorRGBA::White(), -327.0f);
                }
                if (rule->cloverRequire != "none") {
                    if (const MaterialDef* md = progression_->FindMaterial(rule->cloverRequire)) {
                        sprites_->DrawSprite("spr_craft_material", md->iconIndex, 805.0f, 330.0f, 0.85f, 0.85f,
                                             0.0f, ColorRGBA::White(), -327.0f);
                    }
                }
            }
        }

        if (cdef) {
            const CardShapeStats& st = cdef->GetShape(curShape);
            const int nextStar = std::min(ProgressionSystem::kMaxCardStarLevel, curStar + 1);
            const int goldNeed = progression_->GetUpgradeCardGoldCost(nextStar);
            if (text_) {
                char title[160];
                std::snprintf(title, sizeof(title), "%s  [★ %d / 16 星 · %d转]", st.name.c_str(), curStar, curShape);
                text_->DrawTextStyled(title, 655.0f, 142.0f, 25.0, 0xFFFFE382u, 680.0,
                                      TextStyleSpec::Title(true), -328.0f, true, true);
            }

            // Compact current -> next star comparison inside the top blue beam, clear of cat ears/face.
            if (text_) {
                char cmp1[192];
                char cmp2[192];
                std::snprintf(cmp1, sizeof(cmp1), "耐久 %.0f→%.0f   攻击 %.0f→%.0f",
                              st.hp[static_cast<size_t>(curStar)], st.hp[static_cast<size_t>(nextStar)],
                              st.atk[static_cast<size_t>(curStar)], st.atk[static_cast<size_t>(nextStar)]);
                std::snprintf(cmp2, sizeof(cmp2), "冷却 %.2fs→%.2fs   火苗 %d→%d",
                              static_cast<float>(st.cooldown[static_cast<size_t>(curStar)]) / 60.0f,
                              static_cast<float>(st.cooldown[static_cast<size_t>(nextStar)]) / 60.0f,
                              st.cost[static_cast<size_t>(curStar)],
                              st.cost[static_cast<size_t>(nextStar)]);
                text_->DrawTextAligned(cmp1, 470.0f, 72.0f, 15.5, 0xFFF5EFE3u, 540.0,
                                       TextStyleSpec::Body(true), 0.5f, 0.5f, -328.0f);
                text_->DrawTextAligned(cmp2, 470.0f, 98.0f, 15.5, 0xFFF5EFE3u, 540.0,
                                       TextStyleSpec::Body(true), 0.5f, 0.5f, -328.0f);
            }

            // Feedback / hint banner between card slot and clover selector.
            const bool hasFeedback = !craftFeedbackMsg_.empty();
            DrawRoundedPanel({325.0f, 530.0f, 660.0f, 32.0f}, hasFeedback ? 0x3A1B10E8u : 0x22160CE0u, 10.0f, -325.0f);
            if (text_) {
                const std::string fb = hasFeedback ? craftFeedbackMsg_ : "转职与技能可在背包卡片编辑中调整";
                text_->DrawTextStyled(fb, 655.0f, 546.0f, 17.0,
                                      hasFeedback ? craftFeedbackColor_ : 0xFFC8D8EEu, 620.0,
                                      TextStyleSpec::Button(true), -328.0f, true, true);
            }

            // 4399 clover tiers 0..4 with stock counts and multipliers.
            const int cloverIconIdx[5] = {-1, 3, 4, 5, 9};
            for (int i = 0; i < 5; ++i) {
                const float cx = 412.0f + static_cast<float>(i) * 108.0f;
                const Rect btn{cx - 52.0f, 567.0f, 104.0f, 54.0f};
                const bool sel = (craftCloverTier_ == i);
                const bool hov = btn.Contains(input.mouseX, input.mouseY);
                DrawRoundedPanel(btn, sel ? 0xD99A3CF5u : (hov ? 0x6B4A2AE8u : 0x332417E6u), 10.0f, -326.0f);
                const int stock = (i > 0) ? progression_->GetMaterialCount(*saveData_, "clover_" + std::to_string(i)) : 0;
                if (sprites_) {
                    int iconFrame = cloverIconIdx[i];
                    if (iconFrame < 0) {
                        if (const MaterialDef* md = progression_->FindMaterial("clover_1")) iconFrame = md->iconIndex;
                    }
                    if (iconFrame >= 0) {
                        const ColorRGBA tint = (i == 0) ? ColorRGBA{0.55f, 0.55f, 0.58f, 1.0f} : ColorRGBA::White();
                        sprites_->DrawSprite("spr_craft_material", iconFrame, btn.x + 15.0f, btn.CenterY(), 0.44f, 0.44f,
                                             0.0f, tint, -328.0f);
                    }
                }
                if (text_) {
                    char tierTop[32];
                    if (i == 0) std::snprintf(tierTop, sizeof(tierTop), "0阶 1.0x");
                    else std::snprintf(tierTop, sizeof(tierTop), "%d阶 %.1fx", i,
                                       static_cast<double>(ProgressionSystem::Get4399CloverMultiplier(i)));
                    text_->DrawTextAligned(tierTop, btn.x + 31.0f, btn.CenterY() - 10.5f, 12.2,
                                           0xFFFFFAEEu, 69.0, TextStyleSpec::Body(false),
                                           0.0f, 0.5f, -328.0f);
                    char tierBottom[40];
                    if (i == 0) std::snprintf(tierBottom, sizeof(tierBottom), "不使用");
                    else std::snprintf(tierBottom, sizeof(tierBottom), "×%d", stock);
                    const uint32_t stockCol = (i > 0 && stock <= 0) ? 0xFFFF8A6Au : 0xFFE8DCC8u;
                    text_->DrawTextAligned(tierBottom, btn.x + 31.0f, btn.CenterY() + 10.5f, 12.0,
                                           stockCol, 69.0, TextStyleSpec::Body(false),
                                           0.0f, 0.5f, -328.0f);
                }
            }

            // Live success rate & 6-star+ drop-risk warning.
            const float rate = progression_->Compute4399CraftSuccessRate(curStar, craftCloverTier_);
            const bool highRisk = (nextStar >= 6 && curStar < ProgressionSystem::kMaxCardStarLevel);
            if (text_) {
                char rateLine[192];
                uint32_t rateColor = 0xFF5A3A14u;
                if (curStar >= ProgressionSystem::kMaxCardStarLevel) {
                    std::snprintf(rateLine, sizeof(rateLine), "已满 16 星");
                } else if (highRisk) {
                    if (craftInsuranceOn_) {
                        std::snprintf(rateLine, sizeof(rateLine), "当前成功率：%.1f%%（已开启保级保护）",
                                      static_cast<double>(rate));
                        rateColor = 0xFF1F6A2Au;
                    } else {
                        std::snprintf(rateLine, sizeof(rateLine), "当前成功率：%.1f%%（未购保险失败掉1星）",
                                      static_cast<double>(rate));
                        rateColor = 0xFF5A3212u;
                    }
                } else {
                    std::snprintf(rateLine, sizeof(rateLine), "当前成功率：%.1f%%（失败不掉星）",
                                  static_cast<double>(rate));
                }
                text_->DrawTextAligned(rateLine, 655.0f, 644.0f, 18.5, rateColor, 660.0,
                                       TextStyleSpec::CleanInk(true, 700), 0.5f, 0.5f, -328.0f);
            }

            // Star-protection insurance toggle.
            DrawOptionToggle(405.0f, 682.0f, craftInsuranceOn_, input, -329.0f);
            if (text_) {
                char insLine[160];
                const int fee = progression_->Get4399CraftInsuranceFee(nextStar);
                if (nextStar >= 6 && curStar < ProgressionSystem::kMaxCardStarLevel) {
                    std::snprintf(insLine, sizeof(insLine), "保级保险：%d 金币（失败不掉星）", fee);
                } else {
                    std::snprintf(insLine, sizeof(insLine), "保级保险（6星及以上生效）");
                }
                const bool insProtected = craftInsuranceOn_ && highRisk;
                text_->DrawTextStyled(insLine, 442.0f, 682.0f, 17.5,
                                      insProtected ? 0xFF1F6A2Au : 0xFF5A3A14u, 430.0,
                                      TextStyleSpec::CleanInk(false, 700), -328.0f, false, true);
            }

            if (text_) {
                char reqGold[32];
                std::snprintf(reqGold, sizeof(reqGold), "%d", curStar >= 16 ? 0 : goldNeed);
                text_->DrawTextAligned(reqGold, 904.0f, 840.0f, 20.0, 0xFFFFE266u, 120.0,
                                       TextStyleSpec::HudDigit(false), 1.0f, 0.5f, -328.0f);
            }
        }

        const Rect confirmR{520.0f, 720.0f, 270.0f, 76.0f};
        if (sprites_) {
            sprites_->DrawSprite("spr_craft_confirm_btn", confirmR.Contains(input.mouseX, input.mouseY) ? 1 : 0,
                                 confirmR.CenterX(), confirmR.CenterY(), 1.8f, 1.8f, 0.0f,
                                 curStar >= 16 ? ColorRGBA{0.7f, 0.7f, 0.7f, 1.0f} : ColorRGBA::White(),
                                 -327.0f);
        } else {
            DrawCommonButton(confirmR.CenterX(), confirmR.CenterY(), 1.45f,
                             curStar >= 16 ? "已满 16 星" : "强化升星",
                             confirmR.Contains(input.mouseX, input.mouseY), false, -327.0f, 23.0);
        }

        // Right 7-col Card Grid
        const int totalRows = std::max(8, (static_cast<int>(saveData_->cards.size()) + 6) / 7);
        for (int r = 0; r < totalRows; ++r) {
            const float cy = 168.0f + static_cast<float>(r) * 96.0f - scrollY_;
            if (cy < 124.0f || cy > 878.0f) continue;
            for (int c = 0; c < 7; ++c) {
                const float cx = 1140.0f + static_cast<float>(c) * 84.0f;
                if (sprites_) {
                    sprites_->DrawSprite("spr_package_slot_bg", 0, cx, cy, 0.88f, 0.88f, 0.0f,
                                         ColorRGBA::White(), -324.0f);
                }
                const size_t idx = static_cast<size_t>(r * 7 + c);
                if (idx < saveData_->cards.size() && drawCardFn_) {
                    const auto& card = saveData_->cards[idx];
                    const bool sel = (card.id == selectedCardId_);
                    const bool hov = Rect{cx - 40.0f, cy - 45.0f, 80.0f, 90.0f}.Contains(input.mouseX, input.mouseY);
                    drawCardFn_(card.id, card.shape, card.star, cx, cy, 0.245f, -327.0f, false, sel, hov);
                }
            }
        }
        DrawScrollbar(1762.0f, 130.0f, 740.0f, scrollY_, std::max(0.0f, static_cast<float>(totalRows) * 96.0f - 732.0f), -330.0f);
    } else {
        // Gem Synthesis & Upgrade Altar
        const GemDef* gdef = progression_->FindGem(selectedGemId_);
        const int gemLv = gdef ? progression_->GetGemLevel(*saveData_, gdef->id) : 0;
        if (gdef) {
            if (sprites_) {
                sprites_->DrawSprite("spr_package_gem_bg", 0, 470.0f, 300.0f, 1.25f, 1.25f, 0.0f, ColorRGBA::White(), -326.0f);
                sprites_->DrawSprite(gdef->icon, 0, 470.0f, 300.0f, 1.25f, 1.25f, 0.0f, ColorRGBA::White(), -327.0f);
            }
            if (text_) {
                char title[160];
                std::snprintf(title, sizeof(title), "%s  [Lv.%d / %d]", gdef->name.c_str(), gemLv, gdef->maxLevel);
                text_->DrawTextStyled(title, 655.0f, 140.0f, 25.0, 0xFFFFE382u, 660.0,
                                      TextStyleSpec::Title(true), -328.0f, true, true);
                DrawRoundedPanel({600.0f, 196.0f, 370.0f, 184.0f}, 0x2A1B10E4u, 14.0f, -325.0f);
                text_->DrawTextStyled(gdef->description + "\n镶嵌槽位：" + WeaponSlotLabel(gdef->slot),
                                      620.0f, 216.0f, 18.0, 0xFFF5EFE3u, 330.0,
                                      TextStyleSpec::Body(false), -328.0f);
            }
            const auto statLines = progression_->GetGemStatLines(*saveData_, gdef->id, gemLv);
            DrawRoundedPanel({360.0f, 400.0f, 590.0f, 210.0f}, 0x2A1B10E6u, 14.0f, -325.0f);
            if (text_) {
                char statTitle[96];
                std::snprintf(statTitle, sizeof(statTitle), "当前星级数值（Lv.%d）", gemLv);
                text_->DrawTextStyled(statTitle, 390.0f, 416.0f, 19.5, 0xFFFFE58Au, 530.0,
                                      TextStyleSpec::Button(false), -328.0f);
                for (size_t gi = 0; gi < statLines.size() && gi < 4; ++gi) {
                    text_->DrawTextStyled(statLines[gi], 390.0f, 452.0f + static_cast<float>(gi) * 34.0f,
                                          20.5, 0xFFF9F2E6u, 530.0,
                                          TextStyleSpec::Body(false), -328.0f);
                }
            }
        }
        const Rect confirmR{520.0f, 720.0f, 270.0f, 76.0f};
        if (sprites_) {
            sprites_->DrawSprite("spr_craft_confirm_btn", confirmR.Contains(input.mouseX, input.mouseY) ? 1 : 0,
                                 confirmR.CenterX(), confirmR.CenterY(), 1.8f, 1.8f, 0.0f,
                                 ColorRGBA::White(), -327.0f);
        } else {
            DrawCommonButton(confirmR.CenterX(), confirmR.CenterY(), 1.45f, "合成强化宝石",
                             confirmR.Contains(input.mouseX, input.mouseY), false, -327.0f, 22.0);
        }

        const auto& gems = progression_->GetGems();
        for (size_t i = 0; i < gems.size(); ++i) {
            const int col = static_cast<int>(i) % 3;
            const int row = static_cast<int>(i) / 3;
            const Rect cell{1112.0f + static_cast<float>(col) * 206.0f,
                            142.0f + static_cast<float>(row) * 124.0f - scrollY_,
                            192.0f, 110.0f};
            if (cell.y < 110.0f || cell.y > 875.0f) continue;
            const bool sel = (gems[i].id == selectedGemId_);
            const bool hov = cell.Contains(input.mouseX, input.mouseY);
            DrawRoundedPanel(cell, sel ? 0x4D3618EEu : (hov ? 0x352516E0u : 0x23180FD8u), 14.0f, -324.0f);
            if (sprites_) {
                sprites_->DrawSprite(gems[i].icon, 0, cell.x + 48.0f, cell.CenterY(), 0.85f, 0.85f, 0.0f,
                                     ColorRGBA::White(), -327.0f);
            }
            if (text_) {
                text_->DrawTextStyled(gems[i].name, cell.x + 88.0f, cell.y + 18.0f, 17.5, 0xFFFFE58Au, 96.0,
                                      TextStyleSpec::Button(false), -328.0f);
                char lvStr[32];
                std::snprintf(lvStr, sizeof(lvStr), "Lv.%d", progression_->GetGemLevel(*saveData_, gems[i].id));
                text_->DrawTextStyled(lvStr, cell.x + 88.0f, cell.y + 68.0f, 17.0, 0xFF9EFF82u, 96.0,
                                      TextStyleSpec::HudDigit(false), -328.0f);
            }
        }
    }

    DrawCloseButton(1745.0f, 78.0f, -335.0f, input);
}

// ============================================================================
// 4. Cookbook Modal (spr_cookbook_bg — 30 Recipes across 3 Tiers)
// ============================================================================

std::vector<const CookbookDef*> TownPanelsUI::FilteredCookbooks() const {
    std::vector<const CookbookDef*> out;
    if (!progression_) return out;
    for (const auto& c : progression_->GetCookbooks()) {
        if (c.rank == cookbookTier_) out.push_back(&c);
    }
    return out;
}

void TownPanelsUI::TickCookbook(const InputState& input) {
    if (!saveData_ || !progression_) return;

    const auto list = FilteredCookbooks();
    selectedCookbookIdx_ = std::clamp(selectedCookbookIdx_, 0, std::max(0, static_cast<int>(list.size()) - 1));

    const Rect listArea{370.0f, 355.0f, 430.0f, 540.0f};
    const float maxScroll = std::max(0.0f, static_cast<float>(list.size()) * 76.0f - listArea.h + 16.0f);
    bool suppressTap = false;
    HandleScrollArea(input, listArea, 808.0f, 360.0f, 525.0f, maxScroll, suppressTap);

    if (!input.leftPressed || suppressTap) return;

    if (HitCloseButton(1670.0f, 130.0f, input)) {
        PlayClick();
        Close();
        return;
    }

    // 3 tier tabs at x=584, y=205/260/315
    for (int t = 0; t < 3; ++t) {
        const float ty = 205.0f + static_cast<float>(t) * 55.0f;
        if (Rect{390.0f, ty - 22.0f, 388.0f, 44.0f}.Contains(input.mouseX, input.mouseY)) {
            cookbookTier_ = t;
            selectedCookbookIdx_ = 0;
            scrollY_ = scrollTargetY_ = 0.0f;
            PlayClick();
            return;
        }
    }

    // Recipe list selection
    if (listArea.Contains(input.mouseX, input.mouseY)) {
        for (size_t i = 0; i < list.size(); ++i) {
            const float ry = 392.0f + static_cast<float>(i) * 76.0f - scrollY_;
            if (ry < 350.0f || ry > 895.0f) continue;
            if (Rect{390.0f, ry - 32.0f, 388.0f, 64.0f}.Contains(input.mouseX, input.mouseY)) {
                selectedCookbookIdx_ = static_cast<int>(i);
                PlayClick();
                return;
            }
        }
    }

    // Equip / Unequip button at (1285, 868)
    if (!list.empty() && Rect{1160.0f, 834.0f, 250.0f, 68.0f}.Contains(input.mouseX, input.mouseY)) {
        const CookbookDef* cb = list[static_cast<size_t>(selectedCookbookIdx_)];
        const bool wasEq = progression_->IsCookbookEquipped(*saveData_, cb->id);
        if (progression_->ToggleCookbook(*saveData_, cb->id)) {
            NotifySaveChanged();
            PlayClick(0.90f);
            if (toastFn_) {
                toastFn_((wasEq ? "已卸下食谱：" : "已装配食谱：") + cb->title);
            }
        } else {
            PlayClick(0.60f);
            if (toastFn_) toastFn_("该品阶最多同时装配 2 道食谱，请先卸下一道再装配！");
        }
    }
}

void TownPanelsUI::RenderCookbook(const InputState& input, uint64_t appTick) {
    (void)appTick;
    if (!saveData_ || !progression_) return;

    if (sprites_) {
        sprites_->DrawSprite("spr_cookbook_bg", 0, 960.0f, 540.0f, 0.9f, 0.9f, 0.0f, ColorRGBA::White(), -320.0f);
    }

    const char* tierNames[3] = {"上等佳肴", "秘制佳肴", "极品佳肴"};
    for (int t = 0; t < 3; ++t) {
        const float ty = 205.0f + static_cast<float>(t) * 55.0f;
        const bool active = (cookbookTier_ == t);
        if (sprites_) {
            sprites_->DrawSprite("spr_cookbook_select_btn", active ? 1 : 0, 584.0f, ty, 0.92f, 0.92f, 0.0f,
                                 ColorRGBA::White(), -325.0f);
        }
        if (text_) {
            text_->DrawTextStyled(tierNames[t], 584.0f, ty, 20.5, active ? 0xFFFFE584u : 0xFFF5ECE0u,
                                  320.0, TextStyleSpec::Button(true), -327.0f, true, true);
        }
    }

    const auto list = FilteredCookbooks();
    selectedCookbookIdx_ = std::clamp(selectedCookbookIdx_, 0, std::max(0, static_cast<int>(list.size()) - 1));
    for (size_t i = 0; i < list.size(); ++i) {
        const float ry = 392.0f + static_cast<float>(i) * 76.0f - scrollY_;
        if (ry < 355.0f || ry > 890.0f) continue;
        const CookbookDef* cb = list[i];
        const bool sel = (static_cast<int>(i) == selectedCookbookIdx_);
        const bool eq = progression_->IsCookbookEquipped(*saveData_, cb->id);

        if (sprites_) {
            sprites_->DrawSprite("spr_cookbook_list_btn", sel ? 1 : 0, 584.0f, ry, 0.95f, 1.05f, 0.0f,
                                 ColorRGBA::White(), -325.0f);
            sprites_->DrawSprite("spr_cookbook_icon", std::clamp(cb->icon, 0, 36), 432.0f, ry,
                                 1.15f, 1.15f, 0.0f, ColorRGBA::White(), -327.0f);
        }
        if (text_) {
            text_->DrawTextStyled(cb->title + (eq ? "  [已装配]" : ""), 468.0f, ry - 24.0f, 19.0,
                                  eq ? 0xFF9EFF82u : 0xFFFFF5E2u, 295.0, TextStyleSpec::Button(false), -328.0f);
            text_->DrawTextStyled(cb->tinyDesc, 468.0f, ry + 3.0f, 16.5,
                                  0xFFE0D5C5u, 295.0, TextStyleSpec::Body(false), -328.0f);
        }
    }
    DrawScrollbar(808.0f, 360.0f, 525.0f, scrollY_, std::max(0.0f, static_cast<float>(list.size()) * 76.0f - 524.0f), -330.0f);

    // Right Detail & Active Equipped Summary
    if (text_) {
        // Equipped slots in current tier
        const auto& eqIds = saveData_->equippedCookbook[static_cast<size_t>(std::clamp(cookbookTier_, 0, 2))];
        for (int slot = 0; slot < 2; ++slot) {
            const float sy = (slot == 0) ? 280.0f : 565.0f;
            if (slot < static_cast<int>(eqIds.size())) {
                if (const CookbookDef* eqCb = progression_->FindCookbook(eqIds[static_cast<size_t>(slot)])) {
                    if (sprites_) {
                        sprites_->DrawSprite("spr_cookbook_icon", std::clamp(eqCb->icon, 0, 36),
                                             1110.0f, sy, 1.75f, 1.75f, 0.0f, ColorRGBA::White(), -327.0f);
                    }
                    text_->DrawTextStyled(eqCb->title, 1185.0f, sy - 42.0f, 23.0, 0xFF4C2E0Eu,
                                          390.0, TextStyleSpec::InkOnLight(false), -328.0f);
                    text_->DrawTextStyled(eqCb->desc, 1185.0f, sy - 4.0f, 18.5, 0xFF6B441Cu,
                                          390.0, TextStyleSpec::InkOnLight(false), -328.0f);
                    continue;
                }
            }
            text_->DrawTextStyled("空置食谱槽位", 1185.0f, sy - 22.0f, 21.0, 0xFF7A5A36u,
                                  380.0, TextStyleSpec::InkOnLight(false), -328.0f);
            text_->DrawTextStyled("点击左侧佳肴并按下方【装配食谱】即可生效", 1185.0f, sy + 14.0f, 17.5,
                                  0xFF8C6B46u, 385.0, TextStyleSpec::InkOnLight(false), -328.0f);
        }

        if (!list.empty()) {
            const CookbookDef* cur = list[static_cast<size_t>(selectedCookbookIdx_)];
            const bool isEq = progression_->IsCookbookEquipped(*saveData_, cur->id);
            text_->DrawTextStyled("当前选中：" + cur->title + "\n加成效果：" + cur->desc,
                                  1008.0f, 734.0f, 19.0, 0xFFFFE694u, 558.0, TextStyleSpec::Body(false), -328.0f);
            text_->DrawTextStyled("每品阶最多装配 2 道食谱", 1008.0f, 820.0f, 17.0,
                                  0xFF8C6B46u, 558.0, TextStyleSpec::CleanInk(false, 600), -328.0f);

            const Rect actBtn{1160.0f, 834.0f, 250.0f, 68.0f};
            const bool actHov = actBtn.Contains(input.mouseX, input.mouseY);
            if (sprites_) {
                sprites_->DrawSprite(isEq ? "spr_cookbook_cancel_btn" : "spr_cookbook_equip_btn",
                                     actHov ? 1 : 0, actBtn.CenterX(), actBtn.CenterY(),
                                     0.9f, 0.9f, 0.0f, ColorRGBA::White(), -327.0f);
            } else {
                DrawCommonButton(actBtn.CenterX(), actBtn.CenterY(), 1.38f,
                                 isEq ? "卸下该食谱" : "装配该食谱",
                                 actHov, false, -327.0f, 22.0);
            }
        }
    }

    DrawCloseButton(1670.0f, 130.0f, -335.0f, input);
}

// ============================================================================
// 5. Task Board Modal (spr_task_bg — 93 Main / Side / Challenge Tasks)
// ============================================================================

std::vector<const TaskDef*> TownPanelsUI::FilteredTasks() const {
    std::vector<const TaskDef*> out;
    if (!progression_) return out;
    const char* want = (taskTab_ == 0) ? "main_task" : (taskTab_ == 1) ? "side_task" : "challenge_task";
    for (const auto& t : progression_->GetTasks()) {
        if (t.type == want) out.push_back(&t);
    }
    return out;
}

void TownPanelsUI::TickTask(const InputState& input) {
    if (!saveData_ || !progression_) return;

    const auto list = FilteredTasks();
    selectedTaskIdx_ = std::clamp(selectedTaskIdx_, 0, std::max(0, static_cast<int>(list.size()) - 1));

    const Rect listArea{360.0f, 392.0f, 400.0f, 540.0f};
    const float maxScroll = std::max(0.0f, static_cast<float>(list.size()) * 54.0f - listArea.h + 18.0f);
    bool suppressTap = false;
    HandleScrollArea(input, listArea, 768.0f, 398.0f, 526.0f, maxScroll, suppressTap);

    if (!input.leftPressed || suppressTap) return;

    if (HitCloseButton(1640.0f, 94.0f, input)) {
        PlayClick();
        Close();
        return;
    }

    // 3 task category tabs at x=560, y=250/305/360
    for (int t = 0; t < 3; ++t) {
        const float ty = 250.0f + static_cast<float>(t) * 55.0f;
        if (Rect{395.0f, ty - 22.0f, 330.0f, 44.0f}.Contains(input.mouseX, input.mouseY)) {
            taskTab_ = t;
            selectedTaskIdx_ = 0;
            scrollY_ = scrollTargetY_ = 0.0f;
            PlayClick();
            return;
        }
    }

    if (listArea.Contains(input.mouseX, input.mouseY)) {
        for (size_t i = 0; i < list.size(); ++i) {
            const float ry = 420.0f + static_cast<float>(i) * 54.0f - scrollY_;
            if (ry < 388.0f || ry > 935.0f) continue;
            if (Rect{385.0f, ry - 24.0f, 350.0f, 48.0f}.Contains(input.mouseX, input.mouseY)) {
                selectedTaskIdx_ = static_cast<int>(i);
                if (saveData_ && progression_ && list[i]) {
                    progression_->MarkTaskViewed(*saveData_, list[i]->id);
                }
                RefreshTaskCategoryRedDots();
                NotifySaveChanged();
                PlayClick();
                return;
            }
        }
    }

    // Claim reward button at (1260, 932)
    if (!list.empty() && Rect{1140.0f, 898.0f, 240.0f, 68.0f}.Contains(input.mouseX, input.mouseY)) {
        const TaskDef* td = list[static_cast<size_t>(selectedTaskIdx_)];
        if (progression_->IsTaskClaimed(*saveData_, td->id)) {
            PlayClick(0.60f);
            if (toastFn_) toastFn_("该任务奖励已领取！");
        } else if (progression_->EvaluateAndClaimTask(*saveData_, td->id)) {
            NotifySaveChanged();
            PlayClick(0.95f);
            if (toastFn_) toastFn_("恭喜完成任务【" + td->title + "】，奖励已发放至背包！");
        } else {
            PlayClick(0.60f);
            if (toastFn_) toastFn_("尚未达成全部任务条件，快去挑战对应关卡或强化卡片吧！");
        }
        RefreshTaskCategoryRedDots();
    }
}

void TownPanelsUI::RenderTask(const InputState& input, uint64_t appTick) {
    (void)appTick;
    if (!saveData_ || !progression_) return;

    if (sprites_) {
        sprites_->DrawSprite("spr_task_bg", 0, 960.0f, 540.0f, 0.9f, 0.9f, 0.0f, ColorRGBA::White(), -320.0f);
    }

    const char* tabLabels[3] = {"主线任务", "支线任务", "挑战任务"};
    for (int t = 0; t < 3; ++t) {
        const float ty = 250.0f + static_cast<float>(t) * 55.0f;
        const bool active = (taskTab_ == t);
        if (sprites_) {
            sprites_->DrawSprite("spr_task_select_btn", active ? 1 : 0, 560.0f, ty, 1.0f, 1.1f, 0.0f,
                                 ColorRGBA::White(), -325.0f);
        }
        if (text_) {
            text_->DrawTextStyled(tabLabels[t], 560.0f, ty, 20.5, active ? 0xFFFFE584u : 0xFFF5ECE0u,
                                  280.0, TextStyleSpec::Button(true), -327.0f, true, true);
        }
        if (taskCatRedDots_[static_cast<size_t>(t)]) {
            const float dotX = 698.0f;
            const float dotY = ty - 12.0f;
            DrawRoundedPanel({dotX - 10.0f, dotY - 10.0f, 20.0f, 20.0f}, 0x680A0AFFu, 10.0f, -329.0f);
            DrawRoundedPanel({dotX - 7.5f, dotY - 7.5f, 15.0f, 15.0f}, 0xE82A22FFu, 7.5f, -330.0f);
        }
    }

    const auto list = FilteredTasks();
    selectedTaskIdx_ = std::clamp(selectedTaskIdx_, 0, std::max(0, static_cast<int>(list.size()) - 1));
    for (size_t i = 0; i < list.size(); ++i) {
        const float ry = 420.0f + static_cast<float>(i) * 54.0f - scrollY_;
        if (ry < 392.0f || ry > 930.0f) continue;
        const TaskDef* td = list[i];
        const bool sel = (static_cast<int>(i) == selectedTaskIdx_);
        const bool claimed = progression_->IsTaskClaimed(*saveData_, td->id);
        const bool ready = !claimed && progression_->IsTaskCompletable(*saveData_, td->id);

        if (sprites_) {
            sprites_->DrawSprite("spr_task_line_bg", sel ? 1 : 0, 560.0f, ry, 1.12f, 1.35f, 0.0f,
                                 ColorRGBA::White(), -325.0f);
            const int stateIdx = claimed ? 3 : (ready ? 2 : 0);
            sprites_->DrawSprite("spr_task_state", stateIdx, 786.0f, ry - 8.0f, 1.35f, 1.35f, 0.0f,
                                 ColorRGBA::White(), -327.0f);
            sprites_->DrawSprite("spr_task_split", 1, 560.0f, ry + 31.0f, 1.6f, 1.6f, 0.0f,
                                 ColorRGBA::White(), -326.0f);
        }
        if (text_) {
            const std::string prefix = claimed ? "[已领] " : (ready ? "[可领] " : "");
            const uint32_t col = claimed ? 0xFFB8AFA0u : (ready ? 0xFF9EFF82u : 0xFFFFF5E2u);
            text_->DrawTextStyled(prefix + td->title, 405.0f, ry - 12.0f, 18.0, col, 310.0,
                                  TextStyleSpec::Button(false), -328.0f);
        }
    }
    DrawScrollbar(768.0f, 398.0f, 526.0f, scrollY_, std::max(0.0f, static_cast<float>(list.size()) * 54.0f - 522.0f), -330.0f);

    if (!list.empty() && text_) {
        const TaskDef* td = list[static_cast<size_t>(selectedTaskIdx_)];
        const bool claimed = progression_->IsTaskClaimed(*saveData_, td->id);
        const bool ready = !claimed && progression_->IsTaskCompletable(*saveData_, td->id);

        text_->DrawTextStyled(td->title, 1255.0f, 192.0f, 27.0, 0xFF4A2E10u, 600.0,
                              TextStyleSpec::InkOnLight(true), -328.0f, true, true);
        text_->DrawTextStyled(td->desc, 912.0f, 240.0f, 20.0, 0xFF5A3916u, 640.0,
                              TextStyleSpec::InkOnLight(false), -328.0f);

        const auto prog = progression_->GetTaskRequirementProgress(*saveData_, td->id);
        for (size_t r = 0; r < td->requirements.size() && r < 5; ++r) {
            const int curP = (r < prog.size()) ? prog[r].first : 0;
            const int reqP = (r < prog.size()) ? prog[r].second : td->requirements[r].require;
            char reqLine[196];
            std::snprintf(reqLine, sizeof(reqLine), "• %s （%d / %d）",
                          td->requirements[r].desc.c_str(), curP, reqP);
            text_->DrawTextStyled(reqLine, 912.0f, 495.0f + static_cast<float>(r) * 34.0f, 19.0,
                                  curP >= reqP ? 0xFF216E24u : 0xFF5C3A16u, 640.0,
                                  TextStyleSpec::InkOnLight(false), -328.0f);
        }

        for (size_t rw = 0; rw < td->rewards.size() && rw < 4; ++rw) {
            std::string rName = "金币";
            if (td->rewards[rw].type == "exp") rName = "经验";
            else if (td->rewards[rw].type == "item") {
                if (const MaterialDef* md = progression_->FindMaterial(td->rewards[rw].itemId)) rName = md->name;
                else rName = td->rewards[rw].itemId;
            }
            char rwLine[160];
            std::snprintf(rwLine, sizeof(rwLine), "★ %s × %d", rName.c_str(), td->rewards[rw].amount);
            text_->DrawTextStyled(rwLine, 912.0f, 718.0f + static_cast<float>(rw) * 32.0f, 19.5,
                                  0xFF8C4B0Eu, 620.0, TextStyleSpec::InkOnLight(false), -328.0f);
        }

        if (claimed && sprites_) {
            sprites_->DrawSprite("spr_task_complete", 0, 1450.0f, 340.0f, 1.0f, 1.0f, 0.0f, ColorRGBA::White(), -329.0f);
        }

        const Rect claimR{1140.0f, 898.0f, 240.0f, 68.0f};
        const bool claimHov = claimR.Contains(input.mouseX, input.mouseY);
        if (sprites_) {
            if (ready) {
                sprites_->DrawSprite("spr_task_claim_btn", claimHov ? 1 : 0,
                                     claimR.CenterX(), claimR.CenterY(), 1.8f, 1.8f, 0.0f,
                                     ColorRGBA::White(), -328.0f);
            } else {
                sprites_->DrawSprite("spr_task_claim_btn_disabled", 0,
                                     claimR.CenterX(), claimR.CenterY(), 1.8f, 1.8f, 0.0f,
                                     ColorRGBA::White(), -328.0f);
            }
        } else {
            DrawCommonButton(claimR.CenterX(), claimR.CenterY(), 1.38f,
                             claimed ? "已领取奖励" : (ready ? "领取奖励" : "任务进行中"),
                             claimHov, false, -328.0f, 22.0,
                             ready ? 0xFFFFFAEEu : 0xFFD8CFC2u);
        }
    }

    DrawCloseButton(1640.0f, 94.0f, -335.0f, input);
}

// ============================================================================
// 6. Info Island Encyclopedia (84 Cards / 201 Enemies & Bosses / 69 Levels)
// ============================================================================

void TownPanelsUI::TickInfoIsland(const InputState& input) {
    if (!catalog_ || !progression_) return;

    if (infoEditMenuOpen_) {
        if (!input.leftPressed) return;
        const Rect panel{639.0f, 330.0f, 642.0f, 420.0f};
        auto restoreAndClose = [&]() {
            infoPreviewStar_ = infoEditOrigStar_;
            infoPreviewShape_ = infoEditOrigShape_;
            infoPreviewSkill_ = infoEditOrigSkill_;
            infoEditMenuOpen_ = false;
        };
        if (HitCloseButton(1245.0f, 352.0f, input) || !panel.Contains(input.mouseX, input.mouseY)) {
            PlayClick(0.70f);
            restoreAndClose();
            return;
        }
        if (Rect{816.0f, 668.0f, 128.0f, 64.0f}.Contains(input.mouseX, input.mouseY)) {
            infoEditMenuOpen_ = false;
            PlayClick(0.85f);
            if (toastFn_) toastFn_("已更新卡片情报预览");
            return;
        }
        if (Rect{976.0f, 668.0f, 128.0f, 64.0f}.Contains(input.mouseX, input.mouseY)) {
            PlayClick(0.70f);
            restoreAndClose();
            return;
        }
        const auto& cards = catalog_->GetCards();
        int maxShape = 0;
        if (!cards.empty()) {
            const CardDef& cd = cards[static_cast<size_t>(std::clamp(
                infoSelectedIdx_, 0, static_cast<int>(cards.size()) - 1))];
            maxShape = std::max(0, static_cast<int>(cd.shapes.size()) - 1);
        }
        int skillCap = std::clamp(saveData_ ? saveData_->maxSkillLevel : 0, 0, 8);
        if (saveData_) {
            auto it = saveData_->settings.find("showcase_sandbox");
            if (it != saveData_->settings.end() && it->second) skillCap = 8;
        }
        const float rowYs[3] = {460.0f, 540.0f, 620.0f};
        const float btnXs[4] = {760.0f, 830.0f, 1090.0f, 1160.0f};
        for (int row = 0; row < 3; ++row) {
            for (int b = 0; b < 4; ++b) {
                if (!Rect{btnXs[b] - 32.0f, rowYs[row] - 24.0f, 64.0f, 48.0f}.Contains(input.mouseX, input.mouseY)) {
                    continue;
                }
                if (row == 0) {
                    if (b == 0) infoPreviewStar_ = 0;
                    else if (b == 1) infoPreviewStar_ = std::max(0, infoPreviewStar_ - 1);
                    else if (b == 2) infoPreviewStar_ = std::min(16, infoPreviewStar_ + 1);
                    else infoPreviewStar_ = 16;
                } else if (row == 1) {
                    if (b == 0) infoPreviewShape_ = 0;
                    else if (b == 1) infoPreviewShape_ = std::max(0, infoPreviewShape_ - 1);
                    else if (b == 2) infoPreviewShape_ = std::min(maxShape, infoPreviewShape_ + 1);
                    else infoPreviewShape_ = maxShape;
                } else {
                    if (b == 0) infoPreviewSkill_ = 0;
                    else if (b == 1) infoPreviewSkill_ = std::max(0, infoPreviewSkill_ - 1);
                    else if (b == 2) infoPreviewSkill_ = std::min(skillCap, infoPreviewSkill_ + 1);
                    else infoPreviewSkill_ = skillCap;
                }
                PlayClick();
                return;
            }
        }
        return;
    }

    int totalCount = 0;
    if (infoTab_ == 0) totalCount = static_cast<int>(catalog_->GetCards().size());
    else if (infoTab_ == 1) totalCount = static_cast<int>(catalog_->GetEnemies().size());
    else totalCount = static_cast<int>(progression_->GetLevelEncyclopediaOrder().size());

    infoSelectedIdx_ = std::clamp(infoSelectedIdx_, 0, std::max(0, totalCount - 1));

    const Rect leftGrid{132.0f, 138.0f, 780.0f, 780.0f};
    const int cols = (infoTab_ == 2) ? 2 : 4;
    const float rowStep = (infoTab_ == 2) ? 132.0f : 186.0f;
    const float maxScroll = std::max(0.0f, static_cast<float>(kInfoIslandRows) * rowStep - leftGrid.h + 30.0f);
    bool suppressTap = false;
    HandleScrollArea(input, leftGrid, 932.0f, 148.0f, 760.0f, maxScroll, suppressTap);

    if (!input.leftPressed || suppressTap) return;

    if (HitCloseButton(1760.0f, 140.0f, input)) {
        PlayClick();
        Close();
        return;
    }

    // 3 Encyclopedia category tabs at y=85
    const float tabXs[3] = {250.0f, 510.0f, 770.0f};
    for (int t = 0; t < 3; ++t) {
        if (Rect{tabXs[t] - 118.0f, 54.0f, 236.0f, 62.0f}.Contains(input.mouseX, input.mouseY)) {
            infoTab_ = t;
            infoSelectedIdx_ = 0;
            scrollY_ = scrollTargetY_ = 0.0f;
            if (infoTab_ == 2) RefreshInfoIslandRewardCache();
            PlayClick();
            return;
        }
    }

    // Original obj_info_island_edit_btn: opens obj_info_island_edit_menu for preview values.
    if (infoTab_ == 0 && !catalog_->GetCards().empty() &&
        Rect{1630.0f, 188.0f, 120.0f, 54.0f}.Contains(input.mouseX, input.mouseY)) {
        infoEditOrigStar_ = infoPreviewStar_;
        infoEditOrigShape_ = infoPreviewShape_;
        infoEditOrigSkill_ = infoPreviewSkill_;
        const CardDef& cdef = catalog_->GetCards()[static_cast<size_t>(
            std::clamp(infoSelectedIdx_, 0, static_cast<int>(catalog_->GetCards().size()) - 1))];
        const int maxShape = std::max(0, static_cast<int>(cdef.shapes.size()) - 1);
        infoPreviewShape_ = std::clamp(infoPreviewShape_, 0, maxShape);
        int skillCap = std::clamp(saveData_ ? saveData_->maxSkillLevel : 0, 0, 8);
        if (saveData_) {
            auto it = saveData_->settings.find("showcase_sandbox");
            if (it != saveData_->settings.end() && it->second) skillCap = 8;
        }
        infoPreviewSkill_ = std::clamp(infoPreviewSkill_, 0, skillCap);
        infoEditMenuOpen_ = true;
        PlayClick();
        return;
    }

    // Left Grid selection
    if (leftGrid.Contains(input.mouseX, input.mouseY)) {
        for (int i = 0; i < totalCount; ++i) {
            const int c = i % cols;
            const int r = i / cols;
            if (infoTab_ == 2) {
                const Rect cell{146.0f + static_cast<float>(c) * 380.0f,
                                156.0f + static_cast<float>(r) * rowStep - scrollY_,
                                364.0f, 118.0f};
                if (cell.y < 120.0f || cell.y > 900.0f) continue;
                if (cell.Contains(input.mouseX, input.mouseY)) {
                    infoSelectedIdx_ = i;
                    RefreshInfoIslandRewardCache();
                    PlayClick();
                    return;
                }
            } else {
                const float cx = 236.0f + static_cast<float>(c) * 188.0f;
                const float cy = 232.0f + static_cast<float>(r) * rowStep - scrollY_;
                if (cy < 140.0f || cy > 900.0f) continue;
                if (Rect{cx - 84.0f, cy - 84.0f, 168.0f, 168.0f}.Contains(input.mouseX, input.mouseY)) {
                    infoSelectedIdx_ = i;
                    infoPreviewShape_ = 0;
                    infoPreviewSkill_ = 0;
                    PlayClick();
                    return;
                }
            }
        }
    }
}

void TownPanelsUI::RenderInfoIsland(const InputState& input, uint64_t appTick) {
    if (!catalog_ || !progression_) return;

    if (sprites_) {
        sprites_->DrawSprite("spr_info_island_bg_1", 0, 530.0f, 540.0f, 0.45f, 0.45f, 0.0f, ColorRGBA::White(), -320.0f);
        sprites_->DrawSprite("spr_info_island_bg_2", 0, 1380.0f, 540.0f, 1.8f, 1.8f, 0.0f, ColorRGBA::White(), -320.0f);

        const char* tabSprs[3] = {"spr_info_island_select_btn_1", "spr_info_island_select_btn_2", "spr_info_island_select_btn_3"};
        const float tabXs[3] = {250.0f, 510.0f, 770.0f};
        for (int t = 0; t < 3; ++t) {
            sprites_->DrawSprite(tabSprs[t], infoTab_ == t ? 1 : 0, tabXs[t], 85.0f, 1.65f, 1.65f, 0.0f,
                                 ColorRGBA::White(), -325.0f);
        }
    }

    const int animF = static_cast<int>((appTick / 5u) % 24u);

    if (infoTab_ == 0) {
        const auto& cards = catalog_->GetCards();
        // 4 columns x 35 rows = 140 slots (upstream info_rows = 35).
        for (int r = 0; r < kInfoIslandRows; ++r) {
            const float cy = 232.0f + static_cast<float>(r) * 186.0f - scrollY_;
            if (cy < 155.0f || cy > 885.0f) continue;
            for (int c = 0; c < 4; ++c) {
                const float cx = 236.0f + static_cast<float>(c) * 188.0f;
                const int idx = r * 4 + c;
                const bool sel = (idx < static_cast<int>(cards.size()) && idx == infoSelectedIdx_);
                if (sprites_) {
                    sprites_->DrawSprite("spr_info_island_info_bg", sel ? 1 : 0, cx, cy, 0.66f, 0.62f, 0.0f,
                                         ColorRGBA::White(), -324.0f);
                }
            }
        }
        for (size_t i = 0; i < cards.size(); ++i) {
            const int c = static_cast<int>(i) % 4;
            const int r = static_cast<int>(i) / 4;
            const float cx = 236.0f + static_cast<float>(c) * 188.0f;
            const float cy = 232.0f + static_cast<float>(r) * 186.0f - scrollY_;
            if (cy < 155.0f || cy > 885.0f) continue;
            const bool sel = (static_cast<int>(i) == infoSelectedIdx_);
            const bool hov = Rect{cx - 84.0f, cy - 84.0f, 168.0f, 168.0f}.Contains(input.mouseX, input.mouseY);
            if (drawCardFn_) {
                drawCardFn_(cards[i].id, 0, 3, cx, cy - 10.0f, 0.28f, -327.0f, false, false, hov);
            }
            if (text_) {
                text_->DrawTextStyled(cards[i].GetShape(0).name, cx, cy + 66.0f, 16.5,
                                      sel ? 0xFFFFE382u : 0xFFF5EFE2u, 164.0, TextStyleSpec::Button(true), -328.0f, true, true);
            }
        }
        DrawScrollbar(932.0f, 148.0f, 760.0f, scrollY_, std::max(0.0f, static_cast<float>(kInfoIslandRows) * 186.0f - 750.0f), -330.0f);

        // Right Showcase for Selected Card
        if (!cards.empty() && text_) {
            const CardDef& cd = cards[static_cast<size_t>(std::clamp(infoSelectedIdx_, 0, static_cast<int>(cards.size()) - 1))];
            const int sh = std::clamp(infoPreviewShape_, 0, std::max(0, static_cast<int>(cd.shapes.size()) - 1));
            const int stIdx = std::clamp(infoPreviewStar_, 0, 16);
            const CardShapeStats& st = cd.GetShape(sh);

            if (drawCardFn_) {
                drawCardFn_(cd.id, sh, stIdx, 1105.0f, 255.0f, 0.42f, -327.0f, false, true, true);
            }

            text_->DrawTextStyled(st.name, 1220.0f, 152.0f, 28.0, 0xFFFFE382u, 420.0, TextStyleSpec::Title(false), -328.0f);

            DrawCommonButton(1690.0f, 215.0f, 0.75f, "编辑",
                             Rect{1630.0f, 188.0f, 120.0f, 54.0f}.Contains(input.mouseX, input.mouseY),
                             false, -326.0f, 19.0);

            DrawRoundedPanel({1012.0f, 368.0f, 736.0f, 150.0f}, 0x22160CE6u, 16.0f, -325.0f);
            char statLines[300];
            std::snprintf(statLines, sizeof(statLines),
                          "火苗消耗：%d     |     冷却时间：%.1f 秒     |     攻击间隔：%.2f 秒\n"
                          "卡片耐久：%.0f     |     基础攻击：%.0f     |     射程范围：%.0f\n"
                          "预览技能等级：Lv.%d",
                          st.cost[static_cast<size_t>(stIdx)],
                          static_cast<float>(st.cooldown[static_cast<size_t>(stIdx)]) / 60.0f,
                          static_cast<float>(st.cycle[static_cast<size_t>(stIdx)]) / 60.0f,
                          st.hp[static_cast<size_t>(stIdx)],
                          st.atk[static_cast<size_t>(stIdx)],
                          st.range[static_cast<size_t>(stIdx)],
                          std::clamp(infoPreviewSkill_, 0, 8));
            text_->DrawTextStyled(statLines, 1036.0f, 386.0f, 19.5, 0xFFF5EFE3u, 690.0, TextStyleSpec::Body(false), -328.0f);

            DrawRoundedPanel({1012.0f, 536.0f, 736.0f, 384.0f}, 0x22160CE0u, 16.0f, -325.0f);
            std::string lore = progression_->GetCardInfoDescription(cd.id);
            if (lore.empty()) lore = st.description;
            text_->DrawTextStyled(lore, 1036.0f, 558.0f, 19.5, 0xFFEAE2D4u, 688.0, TextStyleSpec::Body(false), -328.0f);
        }
    } else if (infoTab_ == 1) {
        const auto& enemies = catalog_->GetEnemies();
        for (int r = 0; r < kInfoIslandRows; ++r) {
            const float cy = 232.0f + static_cast<float>(r) * 186.0f - scrollY_;
            if (cy < 155.0f || cy > 885.0f) continue;
            for (int c = 0; c < 4; ++c) {
                const float cx = 236.0f + static_cast<float>(c) * 188.0f;
                const int idx = r * 4 + c;
                const bool sel = (idx < static_cast<int>(enemies.size()) && idx == infoSelectedIdx_);
                if (sprites_) {
                    sprites_->DrawSprite("spr_info_island_info_bg", sel ? 1 : 0, cx, cy, 0.66f, 0.62f, 0.0f,
                                         ColorRGBA::White(), -324.0f);
                }
            }
        }
        for (size_t i = 0; i < enemies.size(); ++i) {
            const int c = static_cast<int>(i) % 4;
            const int r = static_cast<int>(i) / 4;
            const float cx = 236.0f + static_cast<float>(c) * 188.0f;
            const float cy = 232.0f + static_cast<float>(r) * 186.0f - scrollY_;
            if (cy < 155.0f || cy > 885.0f) continue;
            const bool sel = (static_cast<int>(i) == infoSelectedIdx_);
            const EnemyDef& ed = enemies[i];
            const bool isBoss = (catalog_->FindBoss(ed.id) != nullptr);
            if (sprites_) {
                const SpriteMeta* sm = sprites_->FindSprite(ed.spriteName);
                float sc = isBoss ? 0.52f : 0.92f;
                if (sm && !sm->frames.empty() && sm->frames[0].w > 0 && sm->frames[0].h > 0) {
                    sc = std::min(sc, std::min(115.0f / static_cast<float>(sm->frames[0].w),
                                               105.0f / static_cast<float>(sm->frames[0].h)));
                }
                sprites_->DrawSprite(ed.spriteName, sel ? animF : 0, cx, cy + 16.0f, sc, sc, 0.0f,
                                     ColorRGBA::White(), -327.0f);
            }
            if (text_) {
                text_->DrawTextStyled(ed.name, cx, cy + 66.0f, 16.0,
                                      isBoss ? 0xFFFF9E8Au : (sel ? 0xFFFFE382u : 0xFFF5EFE2u),
                                      164.0, TextStyleSpec::Button(true), -328.0f, true, true);
            }
        }
        DrawScrollbar(932.0f, 148.0f, 760.0f, scrollY_, std::max(0.0f, static_cast<float>(kInfoIslandRows) * 186.0f - 750.0f), -330.0f);

        if (!enemies.empty() && text_) {
            const EnemyDef& ed = enemies[static_cast<size_t>(std::clamp(infoSelectedIdx_, 0, static_cast<int>(enemies.size()) - 1))];
            const BossDef* bd = catalog_->FindBoss(ed.id);
            const bool isBoss = (bd != nullptr);

            DrawRoundedPanel({1020.0f, 155.0f, 210.0f, 210.0f}, 0x22160CE8u, 18.0f, -325.0f);
            if (sprites_) {
                const SpriteMeta* sm = sprites_->FindSprite(ed.spriteName);
                float sc = isBoss ? 0.85f : 1.35f;
                if (sm && !sm->frames.empty() && sm->frames[0].w > 0 && sm->frames[0].h > 0) {
                    sc = std::min(sc, std::min(176.0f / static_cast<float>(sm->frames[0].w),
                                               176.0f / static_cast<float>(sm->frames[0].h)));
                }
                sprites_->DrawSprite(ed.spriteName, animF, 1125.0f, 290.0f, sc, sc, 0.0f,
                                     ColorRGBA::White(), -327.0f);
            }

            text_->DrawTextStyled((isBoss ? "[BOSS] " : "[鼠军] ") + ed.name, 1256.0f, 168.0f, 28.0,
                                  isBoss ? 0xFFFF9E8Au : 0xFFFFE382u, 490.0, TextStyleSpec::Title(false), -328.0f);

            char eStats[256];
            std::snprintf(eStats, sizeof(eStats),
                          "生命值：%.0f   |   护甲护盾：%.0f\n"
                          "攻击力：%.0f   |   移动速度：%.2f\n"
                          "出没路线：%s   |   抗灰烬：%s",
                          isBoss ? bd->hp : ed.hp, ed.shield,
                          ed.atk, ed.speed,
                          TargetFeatureLabel(ed.feature),
                          ed.ashProof ? "是（免疫炸弹秒杀）" : "否");
            text_->DrawTextStyled(eStats, 1256.0f, 224.0f, 19.5, 0xFFF5EFE3u, 490.0, TextStyleSpec::Body(false), -328.0f);

            DrawRoundedPanel({1012.0f, 392.0f, 736.0f, 526.0f}, 0x22160CE0u, 16.0f, -325.0f);
            std::string lore = progression_->GetEnemyInfoDescription(ed.id);
            if (lore.empty()) lore = ed.description.empty() ? "美味大陆鼠军精锐，合理搭配减速与范围火力即可克敌制胜。" : ed.description;
            text_->DrawTextStyled(lore, 1036.0f, 416.0f, 19.5, 0xFFEAE2D4u, 688.0, TextStyleSpec::Body(false), -328.0f);
        }
    } else {
        const auto& lvOrder = progression_->GetLevelEncyclopediaOrder();
        for (size_t i = 0; i < lvOrder.size(); ++i) {
            const int c = static_cast<int>(i) % 2;
            const int r = static_cast<int>(i) / 2;
            const Rect cell{146.0f + static_cast<float>(c) * 380.0f,
                            156.0f + static_cast<float>(r) * 132.0f - scrollY_,
                            364.0f, 118.0f};
            if (cell.y < 130.0f || cell.y > 885.0f) continue;
            const InfoIslandLevelEntry* le = progression_->FindLevelInfo(lvOrder[i]);
            if (!le) continue;
            const bool sel = (static_cast<int>(i) == infoSelectedIdx_);
            DrawRoundedPanel(cell, sel ? 0x4E3618EEu : 0x24180FE0u, 14.0f, -324.0f);
            if (sprites_ && !le->sprite.empty()) {
                sprites_->DrawSpriteStretched(le->sprite, 0, cell.x + 10.0f, cell.y + 12.0f, 152.0f, 94.0f,
                                              ColorRGBA::White(), -327.0f,
                                              ShaderMode::ClipRRect, cell.x + 10.0f, cell.y + 12.0f, 152.0f, 94.0f, 10.0f);
            }
            if (text_) {
                text_->DrawTextStyled(le->name, cell.x + 174.0f, cell.y + 24.0f, 20.0,
                                      sel ? 0xFFFFE382u : 0xFFFFF6E6u, 178.0, TextStyleSpec::Button(false), -328.0f);
                text_->DrawTextStyled("点击查看情报", cell.x + 174.0f, cell.y + 68.0f, 16.5,
                                      0xFFCFC4B4u, 178.0, TextStyleSpec::Body(false), -328.0f);
            }
        }
        const int totalRows = static_cast<int>((lvOrder.size() + 1) / 2);
        DrawScrollbar(932.0f, 148.0f, 760.0f, scrollY_, std::max(0.0f, static_cast<float>(totalRows) * 132.0f - 750.0f), -330.0f);

        if (!lvOrder.empty() && text_) {
            const InfoIslandLevelEntry* le = progression_->FindLevelInfo(
                lvOrder[static_cast<size_t>(std::clamp(infoSelectedIdx_, 0, static_cast<int>(lvOrder.size()) - 1))]);
            if (le) {
                if (infoRewardLevelId_ != le->id) {
                    RefreshInfoIslandRewardCache();
                }
                if (sprites_ && !le->sprite.empty()) {
                    sprites_->DrawSpriteStretched(le->sprite, 0, 1018.0f, 158.0f, 724.0f, 360.0f,
                                                  ColorRGBA::White(), -327.0f,
                                                  ShaderMode::ClipRRect, 1018.0f, 158.0f, 724.0f, 360.0f, 18.0f);
                }
                text_->DrawTextStyled(le->name, 1024.0f, 542.0f, 28.0, 0xFFFFE382u, 700.0,
                                      TextStyleSpec::Title(false), -328.0f);
                DrawRoundedPanel({1018.0f, 592.0f, 724.0f, 324.0f}, 0x22160CE0u, 16.0f, -325.0f);
                text_->DrawTextStyled(le->description, 1042.0f, 608.0f, 18.5, 0xFFEAE2D4u, 676.0,
                                      TextStyleSpec::Body(false), -328.0f);
                if (!infoRewardLines_.empty()) {
                    text_->DrawTextStyled("首通奖励", 1042.0f, 716.0f, 21.0, 0xFFB08A58u, 676.0,
                                          TextStyleSpec::Button(false), -328.0f);
                    for (size_t ri = 0; ri < infoRewardLines_.size() && ri < 7; ++ri) {
                        text_->DrawTextStyled(infoRewardLines_[ri], 1042.0f,
                                              742.0f + static_cast<float>(ri) * 22.0f, 17.5,
                                              0xFFF9F2E6u, 676.0,
                                              TextStyleSpec::Body(false), -328.0f);
                    }
                }
            }
        }
    }

    // Original obj_info_island_edit_menu: adjust preview star / shape / skill.
    if (infoEditMenuOpen_) {
        DrawRoundedPanel({0.0f, 0.0f, kLogicalWidth, kLogicalHeight}, 0x00000080u, 0.0f, -400.0f);
        if (sprites_) {
            sprites_->DrawSprite("spr_pause_menu", 0, 960.0f, 540.0f, 1.8f, 1.8f, 0.0f,
                                 ColorRGBA::White(), -410.0f);
        }
        const auto& cards = catalog_->GetCards();
        int maxShape = 0;
        if (!cards.empty()) {
            const CardDef& cd = cards[static_cast<size_t>(std::clamp(
                infoSelectedIdx_, 0, static_cast<int>(cards.size()) - 1))];
            maxShape = std::max(0, static_cast<int>(cd.shapes.size()) - 1);
        }
        int skillCap = std::clamp(saveData_ ? saveData_->maxSkillLevel : 0, 0, 8);
        if (saveData_) {
            auto it = saveData_->settings.find("showcase_sandbox");
            if (it != saveData_->settings.end() && it->second) skillCap = 8;
        }
        if (text_) {
            text_->DrawTextStyled("情报信息编辑", 960.0f, 378.0f, 30.0, 0xFFFFF6E6u,
                                  420.0, TextStyleSpec::Title(true), -415.0f, true, true);
        }
        const char* rowLabels[3] = {"星级", "转职", "技能"};
        const int rowValues[3] = {infoPreviewStar_, infoPreviewShape_, infoPreviewSkill_};
        const float rowYs[3] = {460.0f, 540.0f, 620.0f};
        const float btnXs[4] = {760.0f, 830.0f, 1090.0f, 1160.0f};
        const char* btnLabels[4] = {"0", "-", "+", "MAX"};
        for (int row = 0; row < 3; ++row) {
            if (text_) {
                text_->DrawTextStyled(rowLabels[row], 704.0f, rowYs[row], 22.0, 0xFFFFF5E2u,
                                      70.0, TextStyleSpec::Button(true), -415.0f);
            }
            if (sprites_) {
                sprites_->DrawSprite("spr_package_number_bg", 0, 960.0f, rowYs[row], 0.75f, 0.75f,
                                     0.0f, ColorRGBA::White(), -415.0f);
            }
            if (text_) {
                const int maxVal = (row == 0) ? 16 : ((row == 1) ? maxShape : skillCap);
                char valBuf[32];
                std::snprintf(valBuf, sizeof(valBuf), "%d/%d", rowValues[row], maxVal);
                text_->DrawTextStyled(valBuf, 960.0f, rowYs[row], 19.0, 0xFFFFF5E2u,
                                      130.0, TextStyleSpec::HudDigit(true), -418.0f, true, true);
            }
            for (int b = 0; b < 4; ++b) {
                const bool hov = Rect{btnXs[b] - 32.0f, rowYs[row] - 24.0f, 64.0f, 48.0f}
                                     .Contains(input.mouseX, input.mouseY);
                DrawCommonButton(btnXs[b], rowYs[row], 0.45f, btnLabels[b], hov, false, -420.0f, 16.0);
            }
        }
        DrawCommonButton(880.0f, 700.0f, 0.75f, "确定",
                         Rect{816.0f, 668.0f, 128.0f, 64.0f}.Contains(input.mouseX, input.mouseY),
                         false, -420.0f, 19.0);
        DrawCommonButton(1040.0f, 700.0f, 0.75f, "取消",
                         Rect{976.0f, 668.0f, 128.0f, 64.0f}.Contains(input.mouseX, input.mouseY),
                         false, -420.0f, 19.0);
        DrawCloseButton(1245.0f, 352.0f, -421.0f, input);
    }

    DrawCloseButton(1760.0f, 140.0f, -335.0f, input);
}

// ============================================================================
// 7. Laboratory Custom JSON Workshop (spr_laboratory_bg)
// ============================================================================

void TownPanelsUI::RebuildLabStages() {
    labStages_.clear();
    if (!progression_ || !catalog_) return;

    auto addStage = [&](const std::string& id, const std::string& title,
                        const std::string& sub, const std::string& jsonStr) {
        LabStageEntry e{};
        e.id = id;
        e.title = title;
        e.subtitle = sub;
        e.rawJson = jsonStr;
        std::string err;
        e.valid = progression_->LoadCustomLevelFromJson(jsonStr, *catalog_, e.parsedCfg, &err);
        if (e.valid) {
            labStages_.push_back(std::move(e));
        }
    };

    addStage("lab_builtin_1", "工坊精选 1：美味实验室标准试炼",
             "内置 JSON 自定义模版 · 白天水陆混合战", ProgressionSystem::BuildSampleLaboratoryLevelJson());
    addStage("lab_builtin_2", "工坊精选 2：熔岩与深海交响",
             "跨章节混合鼠潮 · BOSS 烈焰金刚坐镇", BuildVolcanicUnderseaCustomJson());
    addStage("lab_builtin_3", "工坊精选 3：八章全明星沙漠决战",
             "沙尘暴环境 · 终极 BOSS 阿努比斯鼠降临", BuildDesertAllStarCustomJson());

    if (fs_ && !fs_->GetWritableDir().empty()) {
        const std::string customPath = fs_->GetWritableDir() + "/custom_levels/workshop_custom_1.json";
        std::string diskJson;
        if (ReadTextFilePosix(customPath, diskJson)) {
            addStage("lab_disk_custom", "本地沙箱关卡：workshop_custom_1.json",
                     "读取自沙箱 filesDir/custom_levels/ · 可自由编辑导入", diskJson);
        }
    }
    selectedLabIdx_ = std::clamp(selectedLabIdx_, 0, std::max(0, static_cast<int>(labStages_.size()) - 1));
}

bool TownPanelsUI::WriteAndLoadSandboxCustomStage() {
    if (!fs_ || !progression_ || !catalog_) return false;
    const std::string base = fs_->GetWritableDir();
    if (base.empty()) return false;
    const std::string dir = base + "/custom_levels";
    ::mkdir(dir.c_str(), 0755);
    const std::string path = dir + "/workshop_custom_1.json";
    const std::string payload = BuildVolcanicUnderseaCustomJson();
    if (!WriteTextFilePosix(path, payload)) return false;
    RebuildLabStages();
    for (size_t i = 0; i < labStages_.size(); ++i) {
        if (labStages_[i].id == "lab_disk_custom") {
            selectedLabIdx_ = static_cast<int>(i);
            break;
        }
    }
    return true;
}

void TownPanelsUI::TickLaboratory(const InputState& input) {
    if (!input.leftPressed) return;

    if (HitCloseButton(1692.0f, 94.0f, input)) {
        PlayClick();
        Close();
        return;
    }

    const LabListLayout layout = GetLabListLayout(labStages_.size());
    for (size_t i = 0; i < labStages_.size() && i < static_cast<size_t>(layout.maxItems); ++i) {
        const float iy = layout.startY + static_cast<float>(i) * layout.stepY;
        const Rect row{235.0f, iy, layout.itemW, layout.itemH};
        if (row.Contains(input.mouseX, input.mouseY)) {
            selectedLabIdx_ = static_cast<int>(i);
            PlayClick();
            return;
        }
    }

    // Bottom original function icons: create_room / doctor_shop / my_stages / search_team.
    if (Rect{235.0f, 870.0f, 160.0f, 110.0f}.Contains(input.mouseX, input.mouseY)) {
        if (WriteAndLoadSandboxCustomStage()) {
            PlayClick(0.90f);
            if (toastFn_) toastFn_("已在沙箱 custom_levels/ 生成并校验加载自定义关卡 JSON！");
        } else {
            PlayClick(0.60f);
            if (toastFn_) toastFn_("写入自定义关卡文件失败");
        }
        return;
    }
    const Rect detailPlayRect{kLabDetailX + 70.0f * kLabDetailScale,
                              kLabDetailY + 345.0f * kLabDetailScale,
                              (393.0f - 140.0f) * kLabDetailScale,
                              65.0f * kLabDetailScale};
    if (detailPlayRect.Contains(input.mouseX, input.mouseY) ||
        Rect{1105.0f, 840.0f, 150.0f, 130.0f}.Contains(input.mouseX, input.mouseY)) {
        if (!labStages_.empty()) {
            const auto& st = labStages_[static_cast<size_t>(selectedLabIdx_)];
            if (st.valid && launchCustomFn_) {
                PlayClick(0.95f);
                const LevelConfig cfgCopy = st.parsedCfg;
                const std::string titleCopy = st.title;
                Close();
                launchCustomFn_(cfgCopy, titleCopy);
            }
        }
        return;
    }
    if (Rect{1295.0f, 840.0f, 150.0f, 130.0f}.Contains(input.mouseX, input.mouseY)) {
        PlayClick();
        bool found = false;
        for (size_t i = 0; i < labStages_.size(); ++i) {
            if (labStages_[i].id == "lab_disk_custom") {
                selectedLabIdx_ = static_cast<int>(i);
                found = true;
                break;
            }
        }
        if (toastFn_) toastFn_(found ? "已选中本地沙箱关卡" : "暂无本地自定义关卡，点击创建按钮生成");
        return;
    }
    if (Rect{1485.0f, 840.0f, 150.0f, 130.0f}.Contains(input.mouseX, input.mouseY)) {
        RebuildLabStages();
        PlayClick();
        if (toastFn_) toastFn_("已刷新实验室关卡列表");
        return;
    }
}

void TownPanelsUI::RenderLaboratory(const InputState& input, uint64_t appTick) {
    (void)appTick;
    // spr_laboratory_bg is 951x601 with origin (0,0) -> @1.62f = 1540.6 x 973.6 centered at (190, 53)
    if (sprites_) {
        sprites_->DrawSprite("spr_laboratory_bg", 0, 190.0f, 53.0f, 1.62f, 1.62f, 0.0f, ColorRGBA::White(), -320.0f);
    } else {
        DrawRoundedPanel({190.0f, 53.0f, 1540.0f, 974.0f}, 0x1F2736F4u, 24.0f, -320.0f);
    }

    const LabListLayout layout = GetLabListLayout(labStages_.size());
    const float sc = layout.scale;
    for (size_t i = 0; i < labStages_.size() && i < static_cast<size_t>(layout.maxItems); ++i) {
        const float ix = 235.0f;
        const float iy = layout.startY + static_cast<float>(i) * layout.stepY;
        const Rect row{ix, iy, layout.itemW, layout.itemH};
        const bool sel = (static_cast<int>(i) == selectedLabIdx_);
        const bool hov = row.Contains(input.mouseX, input.mouseY);
        const auto& st = labStages_[i];
        if (sprites_) {
            sprites_->DrawSprite("spr_stage_item", 0, ix, iy, sc, sc, 0.0f,
                                 sel ? ColorRGBA{1.0f, 0.95f, 0.78f, 1.0f}
                                     : (hov ? ColorRGBA{0.94f, 0.97f, 1.0f, 1.0f} : ColorRGBA{0.82f, 0.86f, 0.92f, 1.0f}),
                                 -325.0f);
            if (!st.parsedCfg.mapSprite.empty()) {
                const float px = ix + 9.0f * sc;
                const float py = iy + 35.0f * sc;
                const float pw = 68.0f * sc;
                const float ph = 68.0f * sc;
                sprites_->DrawSpriteStretched(st.parsedCfg.mapSprite, 0, px, py, pw, ph,
                                              ColorRGBA::White(), -326.0f,
                                              ShaderMode::ClipRRect, px, py, pw, ph, 6.0f * sc);
            }
        }
        if (text_) {
            const double titleFont = std::clamp(12.5 * static_cast<double>(sc), 15.5, 20.0);
            text_->DrawTextAligned(st.title, ix + 16.0f * sc, iy + 18.0f * sc, titleFont,
                                   sel ? 0xFF7A3608u : 0xFF173A5Eu, (285.0f - 28.0f) * sc,
                                   TextStyleSpec::CleanInk(false, 700), 0.0f, 0.5f, -328.0f);
            text_->DrawTextAligned(st.subtitle, ix + 86.0f * sc, iy + 42.0f * sc, 13.0,
                                   0xFFEAF4FFu, (285.0f - 98.0f) * sc,
                                   TextStyleSpec::Body(false), 0.0f, 0.0f, -328.0f);
        }
    }

    // Bottom original function icons.
    if (sprites_) {
        const bool createHov = Rect{235.0f, 870.0f, 160.0f, 110.0f}.Contains(input.mouseX, input.mouseY);
        const bool playHov = Rect{1105.0f, 840.0f, 150.0f, 130.0f}.Contains(input.mouseX, input.mouseY);
        const bool mineHov = Rect{1295.0f, 840.0f, 150.0f, 130.0f}.Contains(input.mouseX, input.mouseY);
        const bool searchHov = Rect{1485.0f, 840.0f, 150.0f, 130.0f}.Contains(input.mouseX, input.mouseY);
        sprites_->DrawSprite("spr_create_room", 0, 300.0f, 924.0f, 1.0f, 1.0f, 0.0f,
                             createHov ? ColorRGBA{1.0f, 0.95f, 0.78f, 1.0f} : ColorRGBA::White(), -326.0f);
        sprites_->DrawSprite("spr_doctor_shop", 0, 1175.0f, 902.0f, 0.9f, 0.9f, 0.0f,
                             playHov ? ColorRGBA{1.0f, 0.95f, 0.78f, 1.0f} : ColorRGBA::White(), -326.0f);
        sprites_->DrawSprite("spr_my_stages", 0, 1365.0f, 902.0f, 0.9f, 0.9f, 0.0f,
                             mineHov ? ColorRGBA{1.0f, 0.95f, 0.78f, 1.0f} : ColorRGBA::White(), -326.0f);
        sprites_->DrawSprite("spr_search_team", 0, 1555.0f, 902.0f, 0.9f, 0.9f, 0.0f,
                             searchHov ? ColorRGBA{1.0f, 0.95f, 0.78f, 1.0f} : ColorRGBA::White(), -326.0f);
    }

    // Right preview detail uses original spr_stage_detail, origin (0,0), fully inside y <= 752.
    if (!labStages_.empty()) {
        const auto& st = labStages_[static_cast<size_t>(std::clamp(selectedLabIdx_, 0, static_cast<int>(labStages_.size()) - 1))];
        const float dx = kLabDetailX;
        const float dy = kLabDetailY;
        const float dsc = kLabDetailScale;
        if (sprites_) {
            sprites_->DrawSprite("spr_stage_detail", 0, dx, dy, dsc, dsc, 0.0f,
                                 ColorRGBA::White(), -324.0f);
            if (!st.parsedCfg.mapSprite.empty()) {
                const float mpx = dx + 24.0f * dsc;
                const float mpy = dy + 58.0f * dsc;
                const float mpw = 345.0f * dsc;
                const float mph = 155.0f * dsc;
                sprites_->DrawSpriteStretched(st.parsedCfg.mapSprite, 0, mpx, mpy, mpw, mph,
                                              ColorRGBA::White(), -327.0f,
                                              ShaderMode::ClipRRect, mpx, mpy, mpw, mph, 10.0f);
            }
        }
        if (text_) {
            text_->DrawTextStyled(st.parsedCfg.levelName, dx + 40.0f, dy + 296.0f, 21.5,
                                  0xFFFFE484u, 440.0, TextStyleSpec::Title(false), -328.0f);
            char meta[320];
            const size_t labCardCount = catalog_ ? catalog_->GetCards().size() : static_cast<size_t>(86);
            std::snprintf(meta, sizeof(meta),
                          "战场规格：%d × %d    初始火苗：%d\n"
                          "波次：%d（精英 %d · BOSS %d）    环境：%s\n"
                          "支持全部 %zu 张卡片自由编队出战",
                          st.parsedCfg.mapCols, st.parsedCfg.mapRows, st.parsedCfg.startingFlame,
                          st.parsedCfg.totalWaves, st.parsedCfg.eliteWave, st.parsedCfg.bossWave,
                          st.parsedCfg.timeFeature == LevelTimeFeature::Sandstorm ? "沙漠风暴"
                          : st.parsedCfg.timeFeature == LevelTimeFeature::Fog ? "火山浓雾"
                          : st.parsedCfg.timeFeature == LevelTimeFeature::Night ? "黑夜战场" : "晴朗白昼",
                          labCardCount);
            text_->DrawTextStyled(meta, dx + 40.0f, dy + 328.0f, 15.5, 0xFFE6EEF8u, 440.0,
                                  TextStyleSpec::Body(false), -328.0f);
            text_->DrawTextStyled("立即试玩", dx + 393.0f * dsc * 0.5f, dy + 378.0f * dsc, 21.0,
                                  0xFFFFE484u, 260.0, TextStyleSpec::Button(true), -328.0f, true, true);
        }
    }

    DrawCloseButton(1692.0f, 94.0f, -335.0f, input);
}

// ============================================================================
// 8. Stage 6A Original Global Menus: ConfigMenu / EditMenu / CreditsMenu
// ============================================================================

void TownPanelsUI::TickConfigMenu(const InputState& input) {
    if (!saveData_ || !progression_) return;

    auto applyAudioDrag = [&](float mouseX) {
        const float vol = std::clamp((mouseX - 680.0f) / 560.0f, 0.0f, 1.0f);
        if (configAudioDrag_ == 1) {
            progression_->SetConfigFloat(*saveData_, "cfg_bgm_vol", vol);
            if (audio_) audio_->SetBgmVolume(vol);
            if (vol > 0.01f) configBgmBeforeMute_ = vol;
        } else if (configAudioDrag_ == 2) {
            progression_->SetConfigFloat(*saveData_, "cfg_sfx_vol", vol);
            if (audio_) audio_->SetSfxVolume(vol);
            if (vol > 0.01f) configSfxBeforeMute_ = vol;
        }
    };

    if (configAudioDrag_ != 0) {
        if (input.leftHeld) {
            applyAudioDrag(input.mouseX);
            return;
        }
        configAudioDrag_ = 0;
        NotifySaveChanged();
        NotifyConfigChanged();
        return;
    }
    if (!input.leftPressed) return;

    if (HitCloseButton(1430.0f, 210.0f, input)) {
        PlayClick(0.75f);
        Close();
        return;
    }

    // 4 original top tabs.
    const float tabXs[4] = {600.0f, 840.0f, 1080.0f, 1320.0f};
    for (int i = 0; i < 4; ++i) {
        if (Rect{tabXs[i] - 119.0f, 248.0f, 238.0f, 94.0f}.Contains(input.mouseX, input.mouseY)) {
            if (configTab_ != i) {
                configTab_ = i;
                configAudioDrag_ = 0;
                PlayClick();
            }
            return;
        }
    }

    if (configTab_ == 0) {
        const float sliderYs[2] = {405.0f, 503.0f};
        for (int ch = 0; ch < 2; ++ch) {
            const float sy = sliderYs[ch];
            const Rect muteR{1264.0f, sy - 26.0f, 60.0f, 60.0f};
            if (muteR.Contains(input.mouseX, input.mouseY)) {
                const char* key = (ch == 0) ? "cfg_bgm_vol" : "cfg_sfx_vol";
                const float cur = std::clamp(progression_->GetConfigFloat(*saveData_, key, 0.85f), 0.0f, 1.0f);
                float next = 0.0f;
                if (cur > 0.01f) {
                    if (ch == 0) configBgmBeforeMute_ = cur;
                    else configSfxBeforeMute_ = cur;
                    next = 0.0f;
                } else {
                    next = std::clamp(ch == 0 ? configBgmBeforeMute_ : configSfxBeforeMute_, 0.0f, 1.0f);
                    if (next <= 0.01f) next = 0.85f;
                }
                progression_->SetConfigFloat(*saveData_, key, next);
                if (audio_) {
                    if (ch == 0) audio_->SetBgmVolume(next);
                    else audio_->SetSfxVolume(next);
                }
                NotifySaveChanged();
                NotifyConfigChanged();
                PlayClick();
                return;
            }
            const Rect trackR{660.0f, sy - 38.0f, 620.0f, 76.0f};
            if (trackR.Contains(input.mouseX, input.mouseY)) {
                configAudioDrag_ = ch + 1;
                applyAudioDrag(input.mouseX);
                return;
            }
        }
        if (Rect{900.0f, 606.0f, 420.0f, 68.0f}.Contains(input.mouseX, input.mouseY)) {
            const bool next = !progression_->GetConfigFlag(*saveData_, "cfg_muted", false);
            progression_->SetConfigFlag(*saveData_, "cfg_muted", next);
            if (audio_) audio_->SetMuted(next);
            NotifySaveChanged();
            NotifyConfigChanged();
            PlayClick();
            return;
        }
        return;
    }

    if (configTab_ == 1) {
        if (Rect{688.0f, 338.0f, 64.0f, 64.0f}.Contains(input.mouseX, input.mouseY)) {
            const bool next = !progression_->GetConfigFlag(*saveData_, "cfg_replace_place", false);
            progression_->SetConfigFlag(*saveData_, "cfg_replace_place", next);
            NotifySaveChanged();
            NotifyConfigChanged();
            PlayClick();
            return;
        }
        if (Rect{1128.0f, 338.0f, 64.0f, 64.0f}.Contains(input.mouseX, input.mouseY)) {
            const bool next = !progression_->GetConfigFlag(*saveData_, "cfg_quick_place", false);
            progression_->SetConfigFlag(*saveData_, "cfg_quick_place", next);
            NotifySaveChanged();
            NotifyConfigChanged();
            PlayClick();
            return;
        }
        return;
    }

    if (configTab_ == 2) {
        const float toggleXs[2] = {720.0f, 1160.0f};
        const float rowYs[3] = {350.0f, 450.0f, 550.0f};
        for (int row = 0; row < 3; ++row) {
            for (int col = 0; col < 2; ++col) {
                if (!Rect{toggleXs[col] - 34.0f, rowYs[row] - 34.0f, 68.0f, 68.0f}
                         .Contains(input.mouseX, input.mouseY)) {
                    continue;
                }
                if (row == 0 && col == 0) {
                    const bool next = !progression_->GetConfigFlag(*saveData_, "cfg_screen_shake", true);
                    progression_->SetConfigFlag(*saveData_, "cfg_screen_shake", next);
                } else if (row == 0 && col == 1) {
                    const bool next = !progression_->GetConfigFlag(*saveData_, "cfg_screen_flash", true);
                    progression_->SetConfigFlag(*saveData_, "cfg_screen_flash", next);
                } else if (row == 1 && col == 0) {
                    const int mode = (progression_->GetConfigInt(*saveData_, "cfg_hp_bar_mode", 0) + 1) % 3;
                    progression_->SetConfigInt(*saveData_, "cfg_hp_bar_mode", mode);
                } else if (row == 1 && col == 1) {
                    const bool next = !progression_->GetConfigFlag(*saveData_, "cfg_pause_dim", true);
                    progression_->SetConfigFlag(*saveData_, "cfg_pause_dim", next);
                } else if (row == 2 && col == 0) {
                    const bool next = !progression_->GetConfigFlag(*saveData_, "cfg_show_perf", false);
                    progression_->SetConfigFlag(*saveData_, "cfg_show_perf", next);
                } else {
                    const bool next = !progression_->IsHighFpsInterpEnabled(*saveData_);
                    progression_->SetHighFpsInterpEnabled(*saveData_, next);
                    if (highFpsInterpChangedFn_) highFpsInterpChangedFn_(next);
                }
                NotifySaveChanged();
                NotifyConfigChanged();
                PlayClick();
                return;
            }
        }
        const Rect animR{674.0f, 840.0f, 422.0f, 60.0f};
        if (animR.Contains(input.mouseX, input.mouseY)) {
            const int lvl = std::clamp(static_cast<int>(std::lround((input.mouseX - 753.0f) / 126.0f)), 0, 2);
            progression_->SetConfigInt(*saveData_, "cfg_anim_level", lvl);
            NotifySaveChanged();
            NotifyConfigChanged();
            PlayClick();
            return;
        }
        return;
    }

    if (configTab_ == 3) {
        const int cur = progression_->GetGameDifficulty(*saveData_);
        if (Rect{728.0f, 610.0f, 64.0f, 80.0f}.Contains(input.mouseX, input.mouseY)) {
            progression_->SetGameDifficulty(*saveData_, (cur + 3) % 4);
            NotifySaveChanged();
            NotifyConfigChanged();
            PlayClick();
            return;
        }
        if (Rect{1153.0f, 610.0f, 64.0f, 80.0f}.Contains(input.mouseX, input.mouseY)) {
            progression_->SetGameDifficulty(*saveData_, (cur + 1) % 4);
            NotifySaveChanged();
            NotifyConfigChanged();
            PlayClick();
            return;
        }
    }
}

void TownPanelsUI::RenderConfigMenu(const InputState& input, uint64_t appTick) {
    (void)appTick;
    if (!saveData_ || !progression_) return;

    if (sprites_) {
        sprites_->DrawSprite("spr_option_menu_bg_1", 0, 960.0f, 540.0f, 1.0f, 1.0f, 0.0f,
                             ColorRGBA::White(), -322.0f);
        sprites_->DrawSprite("spr_option_menu_bg_2", 0, 960.0f, 615.0f, 1.0f, 1.0f, 0.0f,
                             ColorRGBA::White(), -324.0f);
        const char* tabSprs[4] = {
            "spr_option_select_btn_1", "spr_option_select_btn_2",
            "spr_option_select_btn_3", "spr_option_select_btn_4",
        };
        const float tabXs[4] = {600.0f, 840.0f, 1080.0f, 1320.0f};
        for (int i = 0; i < 4; ++i) {
            sprites_->DrawSprite(tabSprs[i], configTab_ == i ? 1 : 0, tabXs[i], 295.0f,
                                 1.0f, 1.0f, 0.0f, ColorRGBA::White(), -326.0f);
        }
    } else {
        DrawRoundedPanel({430.0f, 153.0f, 1060.0f, 774.0f}, 0x261B12F5u, 24.0f, -322.0f);
    }

    if (configTab_ == 0) {
        const float bgm = std::clamp(progression_->GetConfigFloat(*saveData_, "cfg_bgm_vol", 0.85f), 0.0f, 1.0f);
        const float sfx = std::clamp(progression_->GetConfigFloat(*saveData_, "cfg_sfx_vol", 0.85f), 0.0f, 1.0f);
        const bool muted = progression_->GetConfigFlag(*saveData_, "cfg_muted", false);
        const float vols[2] = {bgm, sfx};
        const float sliderYs[2] = {405.0f, 503.0f};
        if (sprites_) {
            sprites_->DrawSprite("spr_option_volume_bg", 0, 960.0f, 453.0f, 1.0f, 1.0f, 0.0f,
                                 ColorRGBA::White(), -328.0f);
        }
        for (int ch = 0; ch < 2; ++ch) {
            const float sy = sliderYs[ch];
            const float sx = 680.0f + 560.0f * vols[ch];
            if (sprites_) {
                sprites_->DrawSprite("spr_option_volume_bar", 0, 960.0f, sy, 1.0f, 1.0f, 0.0f,
                                     ColorRGBA::White(), -329.0f);
                sprites_->DrawSprite("spr_option_volume_slider", 0, sx, sy, 1.0f, 1.0f, 0.0f,
                                     ColorRGBA::White(), -330.0f);
                sprites_->DrawSprite("spr_option_mute_btn", vols[ch] <= 0.001f ? 1 : 0, 1292.0f, sy + 3.0f,
                                     1.0f, 1.0f, 0.0f, ColorRGBA::White(), -330.0f);
            }
            if (text_) {
                char pct[32];
                std::snprintf(pct, sizeof(pct), "%d%%", static_cast<int>(std::lround(vols[ch] * 100.0f)));
                text_->DrawTextStyled(pct, 1195.0f, sy - 42.0f, 21.0, 0xFF9DCFECu, 140.0,
                                      TextStyleSpec::HudDigit(true), -331.0f, true, true);
                text_->DrawTextStyled(ch == 0 ? "背景音乐" : "音效", 790.0f, sy - 42.0f, 22.0,
                                      0xFF9DCFECu, 220.0, TextStyleSpec::Button(false), -331.0f);
            }
        }
        DrawOptionToggle(940.0f, 640.0f, muted, input, -329.0f);
        if (text_) {
            text_->DrawTextStyled("全局静音", 1000.0f, 640.0f, 22.0, 0xFFF5EFE2u, 220.0,
                                  TextStyleSpec::Button(false), -331.0f);
        }
    } else if (configTab_ == 1) {
        const bool replaceOn = progression_->GetConfigFlag(*saveData_, "cfg_replace_place", false);
        const bool quickOn = progression_->GetConfigFlag(*saveData_, "cfg_quick_place", false);
        DrawOptionToggle(720.0f, 370.0f, replaceOn, input, -329.0f);
        DrawOptionToggle(1160.0f, 370.0f, quickOn, input, -329.0f);
        if (text_) {
            text_->DrawTextStyled("替换放置", 620.0f, 370.0f, 23.0, 0xFF9DCFECu, 180.0,
                                  TextStyleSpec::Button(true), -330.0f, true, true);
            text_->DrawTextStyled("快速放置", 1060.0f, 370.0f, 23.0, 0xFF9DCFECu, 180.0,
                                  TextStyleSpec::Button(true), -330.0f, true, true);
            text_->DrawTextStyled("替换放置：放置卡片时自动移除本格原有卡片\n快速放置：按下快捷键直接将卡片放到鼠标所在格",
                                  960.0f, 560.0f, 21.0, 0xFFE8E0D2u, 720.0,
                                  TextStyleSpec::Body(true), -330.0f, true, true);
        }
    } else if (configTab_ == 2) {
        const bool shake = progression_->GetConfigFlag(*saveData_, "cfg_screen_shake", true);
        const bool flash = progression_->GetConfigFlag(*saveData_, "cfg_screen_flash", true);
        const int hpMode = std::clamp(progression_->GetConfigInt(*saveData_, "cfg_hp_bar_mode", 0), 0, 2);
        const bool pauseDim = progression_->GetConfigFlag(*saveData_, "cfg_pause_dim", true);
        const bool showPerf = progression_->GetConfigFlag(*saveData_, "cfg_show_perf", false);
        const bool highFps = progression_->IsHighFpsInterpEnabled(*saveData_);
        const int animLvl = std::clamp(progression_->GetConfigInt(*saveData_, "cfg_anim_level", 1), 0, 2);
        DrawOptionToggle(720.0f, 350.0f, shake, input, -329.0f);
        DrawOptionToggle(1160.0f, 350.0f, flash, input, -329.0f);
        DrawOptionToggle(720.0f, 450.0f, hpMode > 0, input, -329.0f);
        DrawOptionToggle(1160.0f, 450.0f, pauseDim, input, -329.0f);
        DrawOptionToggle(720.0f, 550.0f, showPerf, input, -329.0f);
        DrawOptionToggle(1160.0f, 550.0f, highFps, input, -329.0f);
        if (text_) {
            text_->DrawTextStyled("屏幕震动", 620.0f, 350.0f, 22.0, 0xFFF5EFE2u, 160.0,
                                  TextStyleSpec::Button(true), -330.0f, true, true);
            text_->DrawTextStyled("闪烁效果", 1060.0f, 350.0f, 22.0, 0xFFF5EFE2u, 160.0,
                                  TextStyleSpec::Button(true), -330.0f, true, true);
            const char* hpText = (hpMode == 0) ? "血条显示：关" : (hpMode == 1 ? "血条显示：卡片" : "血条显示：全部");
            text_->DrawTextStyled(hpText, 620.0f, 450.0f, 22.0, 0xFFF5EFE2u, 170.0,
                                  TextStyleSpec::Button(true), -330.0f, true, true);
            text_->DrawTextStyled("暂停暗色滤镜", 1060.0f, 450.0f, 22.0, 0xFFF5EFE2u, 170.0,
                                  TextStyleSpec::Button(true), -330.0f, true, true);
            text_->DrawTextStyled("性能 HUD 显示", 620.0f, 550.0f, 22.0, 0xFFF5EFE2u, 170.0,
                                  TextStyleSpec::Button(true), -330.0f, true, true);
            text_->DrawTextStyled("120Hz 平滑插帧", 1050.0f, 550.0f, 20.5, 0xFFF5EFE2u, 180.0,
                                  TextStyleSpec::Button(true), -330.0f, true, true);
        }
        if (sprites_) {
            const float pillXs[3] = {753.0f, 879.0f, 1005.0f};
            sprites_->DrawSprite("spr_option_anim_label", 0, 600.0f, 870.0f, 1.0f, 1.0f, 0.0f,
                                 ColorRGBA::White(), -329.0f);
            sprites_->DrawSprite("spr_option_anim_track", 0, 879.0f, 870.0f, 1.0f, 1.0f, 0.0f,
                                 ColorRGBA::White(), -329.0f);
            sprites_->DrawSprite("spr_option_anim_pill", 0, pillXs[animLvl], 870.0f, 1.0f, 1.0f,
                                 0.0f, ColorRGBA::White(), -330.0f);
        }
        if (text_) {
            const char* animNames[3] = {"关闭", "基础", "完全"};
            const float pillXs[3] = {753.0f, 879.0f, 1005.0f};
            for (int a = 0; a < 3; ++a) {
                if (a == animLvl) {
                    text_->DrawTextStyled(animNames[a], pillXs[a], 870.0f, 19.0,
                                          0xFF4A341Au, 90.0,
                                          TextStyleSpec::CleanInk(true, 700), -331.0f, true, true);
                } else {
                    text_->DrawTextStyled(animNames[a], pillXs[a], 870.0f, 19.0,
                                          0xFFFFFFFFu, 90.0,
                                          TextStyleSpec::Button(true), -331.0f, true, true);
                }
            }
        }
    } else {
        const int difficulty = progression_->GetGameDifficulty(*saveData_);
        if (sprites_) {
            sprites_->DrawSprite("spr_option_menu_difficulty", difficulty, 975.0f, 642.0f, 0.2f, 0.2f,
                                 0.0f, ColorRGBA::White(), -329.0f);
            sprites_->DrawSprite("spr_tower_cake_page_btn", 0, 760.0f, 650.0f, 0.9f, 0.9f, 0.0f,
                                 ColorRGBA::White(), -330.0f);
            sprites_->DrawSprite("spr_tower_cake_page_btn", 1, 1185.0f, 650.0f, -0.9f, 0.9f, 0.0f,
                                 ColorRGBA::White(), -330.0f);
        }
        if (text_) {
            text_->DrawTextStyled(progression_->GetDifficultyName(difficulty), 975.0f, 735.0f, 28.0,
                                  0xFFFFE382u, 360.0, TextStyleSpec::Title(true), -331.0f, true, true);
            const char* desc = difficulty == 0 ? "初始火苗增加 150，敌人血量降低 20%"
                             : difficulty == 1 ? "标准的游戏体验"
                             : difficulty == 2 ? "重新设计的关卡，难度较高"
                             : "在浮空级基础上，所有敌人血量增加 20%，出怪间隔减半";
            text_->DrawTextStyled(desc, 975.0f, 790.0f, 20.0, 0xFFE8E0D2u, 680.0,
                                  TextStyleSpec::Body(true), -331.0f, true, true);
        }
    }

    DrawCloseButton(1430.0f, 210.0f, -335.0f, input);
}

void TownPanelsUI::TickEditMenu(const InputState& input) {
    if (!saveData_ || !progression_) return;
    if (!input.leftPressed) return;

    if (HitCloseButton(1430.0f, 210.0f, input)) {
        PlayClick(0.75f);
        Close();
        return;
    }

    // 5 original save slot buttons (1..5).
    const int activeSlot = std::clamp(getActiveSaveSlotFn_ ? getActiveSaveSlotFn_() : 1, 1, 5);
    for (int i = 0; i < 5; ++i) {
        const float cx = 760.0f + static_cast<float>(i) * 140.0f;
        if (Rect{cx - 66.0f, 417.0f, 132.0f, 70.0f}.Contains(input.mouseX, input.mouseY)) {
            const int slot1to5 = i + 1;
            PlayClick();
            if (slot1to5 != activeSlot) {
                if (switchSaveSlotFn_) switchSaveSlotFn_(slot1to5);
                if (toastFn_) toastFn_("已切换到存档槽 " + std::to_string(slot1to5));
            }
            return;
        }
    }

    // Player name preset cycle.
    if (Rect{680.0f, 310.0f, 520.0f, 76.0f}.Contains(input.mouseX, input.mouseY)) {
        static const char* const kNames[] = {
            "Player", "Spring曙光", "美味冒险家", "鼠军克星", "美食猎人", "FVM-Reborn"
        };
        const int count = static_cast<int>(sizeof(kNames) / sizeof(kNames[0]));
        const std::string cur = progression_->GetPlayerName(*saveData_);
        int curIdx = -1;
        for (int i = 0; i < count; ++i) {
            if (cur == kNames[i]) {
                curIdx = i;
                break;
            }
        }
        const int next = (curIdx + 1) % count;
        progression_->SetPlayerName(*saveData_, kNames[next]);
        NotifySaveChanged();
        PlayClick();
        if (toastFn_) toastFn_(std::string("角色名已切换为：") + kNames[next]);
        return;
    }

    // Player attire switch arrows.
    const auto attires = OwnedPlayerAttireCandidates();
    const int n = std::max(1, static_cast<int>(attires.size()));
    editAttireIdx_ = ((editAttireIdx_ % n) + n) % n;
    auto switchAttire = [&](int delta) {
        editAttireIdx_ = (editAttireIdx_ + delta + n) % n;
        editAttireCount_ = n;
        const std::string id = attires.empty() ? "" : attires[static_cast<size_t>(editAttireIdx_)];
        progression_->EquipPlayerAttire(*saveData_, id.empty() ? "none" : id);
        NotifySaveChanged();
        PlayClick();
        if (toastFn_) {
            const AttireDef* a = progression_->FindAttire(id);
            toastFn_(id.empty() ? "已切换为默认冒险者" : ("已穿戴角色时装：" + (a ? a->name : id)));
        }
    };
    if (Rect{708.0f, 592.0f, 64.0f, 76.0f}.Contains(input.mouseX, input.mouseY)) {
        switchAttire(-1);
        return;
    }
    if (Rect{1348.0f, 592.0f, 64.0f, 76.0f}.Contains(input.mouseX, input.mouseY)) {
        switchAttire(1);
        return;
    }

    // Bottom original spr_common_button function row.
    const float btnXs[5] = {610.0f, 785.0f, 960.0f, 1135.0f, 1310.0f};
    for (int i = 0; i < 5; ++i) {
        if (!Rect{btnXs[i] - 68.0f, 788.0f, 136.0f, 64.0f}.Contains(input.mouseX, input.mouseY)) continue;
        if (i == 0) {
            NotifySaveChanged();
            PlayClick();
            if (toastFn_) toastFn_("角色信息与设置已保存");
        } else if (i == 1) {
            PlayClick();
            if (savePickerFn_) savePickerFn_("import");
            if (toastFn_) toastFn_("请选择要导入的存档 JSON 文件…");
        } else if (i == 2) {
            PlayClick();
            if (savePickerFn_) savePickerFn_("export");
            if (toastFn_) toastFn_("正在导出存档备份 JSON…");
        } else if (i == 3) {
            PlayClick(0.90f);
            if (unlockAllSandboxFn_) {
                unlockAllSandboxFn_();
            } else if (catalog_) {
                progression_->UnlockAllShowcase(*saveData_, *catalog_);
            }
            NotifySaveChanged();
            if (toastFn_) toastFn_("已执行全图鉴解锁");
        } else {
            PlayClick(0.75f);
            Close();
        }
        return;
    }
}

void TownPanelsUI::RenderEditMenu(const InputState& input, uint64_t appTick) {
    (void)appTick;
    if (!saveData_ || !progression_) return;

    if (sprites_) {
        sprites_->DrawSprite("spr_edit_menu_bg_1", 0, 960.0f, 540.0f, 1.0f, 1.0f, 0.0f,
                             ColorRGBA::White(), -322.0f);
        sprites_->DrawSprite("spr_edit_menu_bg_2", 0, 960.0f, 590.0f, 1.0f, 1.0f, 0.0f,
                             ColorRGBA::White(), -324.0f);
    } else {
        DrawRoundedPanel({430.0f, 153.0f, 1060.0f, 774.0f}, 0x261B12F5u, 24.0f, -322.0f);
    }

    if (text_) {
        const std::string playerName = progression_->GetPlayerName(*saveData_);
        constexpr float kPillLeft = 732.0f;
        constexpr float kPillRight = 1388.0f;
        constexpr float kPillCenterY = 357.5f;
        text_->DrawTextAligned(playerName, kPillLeft + 24.0f, kPillCenterY, 26.0,
                               0xFF2C1E10u, 380.0, TextStyleSpec::CleanInk(false, 700),
                               0.0f, 0.5f, -330.0f);
        text_->DrawTextAligned("点击切换预设称号", kPillRight - 20.0f, kPillCenterY, 15.5,
                               0xFF7A6852u, 180.0, TextStyleSpec::CleanInk(false, 600),
                               1.0f, 0.5f, -330.0f);
    }

    // 5 original save slot buttons.
    const int activeSlot = std::clamp(getActiveSaveSlotFn_ ? getActiveSaveSlotFn_() : 1, 1, 5);
    for (int i = 0; i < 5; ++i) {
        const float cx = 760.0f + static_cast<float>(i) * 140.0f;
        const bool hov = Rect{cx - 66.0f, 417.0f, 132.0f, 70.0f}.Contains(input.mouseX, input.mouseY);
        const int frame = (activeSlot == i + 1) ? 2 : (hov ? 1 : 0);
        if (sprites_) {
            sprites_->DrawSprite("spr_save_slot_btn", frame, cx, 452.0f, 1.0f, 1.0f, 0.0f,
                                 ColorRGBA::White(), -329.0f);
        }
        if (text_) {
            text_->DrawTextStyled(std::to_string(i + 1), cx, 452.0f, 24.0,
                                  activeSlot == i + 1 ? 0xFFFFE382u : 0xFFFFFFFFu, 70.0,
                                  TextStyleSpec::HudDigit(true), -331.0f, true, true);
            if (querySaveSlotSummaryFn_) {
                const std::string summary = querySaveSlotSummaryFn_(i + 1);
                if (!summary.empty()) {
                    text_->DrawTextStyled(summary, cx, 504.0f, 14.0, 0xFFE8E0D2u, 132.0,
                                          TextStyleSpec::Body(true), -331.0f, true, true);
                }
            }
        }
    }

    // Player attire preview + original arrow buttons.
    const auto attires = OwnedPlayerAttireCandidates();
    const int n = std::max(1, static_cast<int>(attires.size()));
    const int idx = ((editAttireIdx_ % n) + n) % n;
    const std::string attireId = attires.empty() ? "" : attires[static_cast<size_t>(idx)];
    const AttireDef* ad = progression_->FindAttire(attireId);
    if (sprites_) {
        const std::string icon = (ad && !ad->icon.empty()) ? ad->icon : "spr_player_character";
        sprites_->DrawSprite(icon, 0, 1060.0f, 632.0f, 1.0f, 1.0f, 0.0f, ColorRGBA::White(), -329.0f);
        sprites_->DrawSprite("spr_tower_cake_page_btn", 0, 740.0f, 630.0f, 0.9f, 0.9f, 0.0f,
                             ColorRGBA::White(), -330.0f);
        sprites_->DrawSprite("spr_tower_cake_page_btn", 1, 1380.0f, 630.0f, -0.9f, 0.9f, 0.0f,
                             ColorRGBA::White(), -330.0f);
    }
    if (text_) {
        text_->DrawTextStyled(ad ? ad->name : "默认冒险者", 1060.0f, 710.0f, 22.0, 0xFFF5EFE2u,
                              360.0, TextStyleSpec::Button(true), -330.0f, true, true);
    }

    // Bottom original spr_common_button function row.
    const float btnXs[5] = {610.0f, 785.0f, 960.0f, 1135.0f, 1310.0f};
    const char* labels[5] = {"保存", "导入存档", "导出备份", "全图鉴解锁", "关闭"};
    for (int i = 0; i < 5; ++i) {
        const bool hov = Rect{btnXs[i] - 68.0f, 788.0f, 136.0f, 64.0f}.Contains(input.mouseX, input.mouseY);
        DrawCommonButton(btnXs[i], 820.0f, 0.85f, labels[i], hov, false, -331.0f, 18.0);
    }

    DrawCloseButton(1430.0f, 210.0f, -335.0f, input);
}

void TownPanelsUI::TickCreditsMenu(const InputState& input) {
    if (!input.leftPressed) return;
    if (HitCloseButton(1430.0f, 210.0f, input)) {
        PlayClick(0.75f);
        Close();
        return;
    }
    static const char* const kLinkLabels[5] = {
        "B站主页", "社区主页", "爱发电", "开源仓库", "游戏主页"
    };
    static const char* const kLinkUrls[5] = {
        "https://space.bilibili.com/525306447",
        "https://fvm-reb.top",
        "https://afdian.com/a/FVM_Reborn",
        "https://github.com/Spring-SG/FVM-Reborn",
        "https://www.fvm-reb.top/main",
    };
    const float btnW = 132.0f;
    const float btnH = 56.0f;
    const float gap = 18.0f;
    const float x0 = 594.0f;
    for (int i = 0; i < 5; ++i) {
        const float bx = x0 + static_cast<float>(i) * (btnW + gap);
        if (Rect{bx, 702.0f, btnW, btnH}.Contains(input.mouseX, input.mouseY)) {
            PlayClick();
            if (toastFn_) toastFn_(std::string(kLinkLabels[i]) + "：" + kLinkUrls[i]);
            return;
        }
    }
    // Click blank area closes (upstream credits menu has no panel background).
    PlayClick(0.70f);
    Close();
}

void TownPanelsUI::RenderCreditsMenu(const InputState& input, uint64_t appTick) {
    (void)appTick;

    DrawRoundedPanel({0.0f, 0.0f, kLogicalWidth, kLogicalHeight}, 0x000000B3u, 0.0f, -321.0f);

    if (text_) {
        text_->DrawTextStyled("创作者名单", 960.0f, 244.0f, 36.0, 0xFFF9F2C6u,
                              360.0, TextStyleSpec::Title(true), -330.0f, true, true);
        DrawRoundedPanel({890.0f, 268.0f, 140.0f, 2.0f}, 0x73F9F2C6u, 0.0f, -330.0f);
        text_->DrawTextStyled("除爱发电支持者外，创作者名称均为B站ID", 960.0f, 288.0f, 18.0,
                              0xFFBAD6F0u, 720.0, TextStyleSpec::Body(true), -330.0f, true, true);

        const char* labels[6] = {"主程序", "代码贡献", "关卡设计", "美术资源", "战斗平衡", "实验室关卡"};
        const char* names[6] = {
            "Spring曙光",
            "staystart  苏格拉底的开始  比漆黑更黑的黑暗  碘化钾化镓",
            "启蒙丶起点  泪-永恒  Spring曙光  VESPERHOST",
            "绛音ジャイイン  FVM进化版制作组",
            "泪-永恒",
            "老灵夜  VESPERHOST  泪-永恒",
        };
        for (int i = 0; i < 6; ++i) {
            const float ry = 384.0f + static_cast<float>(i) * 48.0f;
            float tw = 0.0f, th = 0.0f;
            text_->MeasureText(labels[i], 22.0, 400.0, TextStyleSpec::Button(false), tw, th);
            text_->DrawTextStyled(labels[i], 920.0f - tw * 0.5f, ry, 22.0, 0xFFF9F2C6u,
                                  400.0, TextStyleSpec::Button(false), -330.0f, true, true);
            text_->DrawTextStyled(names[i], 1000.0f, ry, 22.0, 0xFFFFFFFFu,
                                  760.0, TextStyleSpec::Button(false), -330.0f);
        }
        text_->DrawTextStyled("ESC或鼠标右键退出", 960.0f, 798.0f, 17.0, 0xFFBAD6F0u,
                              360.0, TextStyleSpec::Body(true), -330.0f, true, true);
    }

    const char* linkLabels[5] = {"B站主页", "社区主页", "爱发电", "开源仓库", "游戏主页"};
    const float btnW = 132.0f;
    const float btnH = 56.0f;
    const float gap = 18.0f;
    const float x0 = 594.0f;
    for (int i = 0; i < 5; ++i) {
        const float bx = x0 + static_cast<float>(i) * (btnW + gap);
        const bool hov = Rect{bx, 702.0f, btnW, btnH}.Contains(input.mouseX, input.mouseY);
        if (sprites_) {
            sprites_->DrawSprite("spr_common_button", hov ? 1 : 0, bx + btnW * 0.5f, 730.0f,
                                 0.846f, 0.846f, 0.0f, ColorRGBA::White(), -330.0f);
        } else {
            DrawRoundedPanel({bx, 702.0f, btnW, btnH}, hov ? 0xE89128FFu : 0xCC741AFFu, 12.0f, -330.0f);
        }
        if (text_) {
            text_->DrawTextStyled(linkLabels[i], bx + btnW * 0.5f, 730.0f, 17.5, 0xFFFFFFFFu,
                                  btnW - 8.0f, TextStyleSpec::Button(true), -332.0f, true, true);
        }
    }

    DrawCloseButton(1430.0f, 210.0f, -335.0f, input);
}

} // namespace fvm
