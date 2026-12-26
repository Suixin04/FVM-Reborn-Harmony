#include "game/rooms/TownPanelsUI.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <dirent.h>
#include <fcntl.h>
#include <sys/stat.h>
#include <unistd.h>

namespace fvm {

namespace {

constexpr int32_t kKeyEsc = 2070;

struct KeybindEntrySpec {
    const char* displayName;
    const char* cfgKey;
    int32_t defaultCode;
};

// Upstream objects/obj_game_init/Create_0.gml:80-105 default keybinds mapped to HarmonyOS keyCodes:
// Shovel = Tab (2049), Slots 1..10 = 1..9,0 (2001..2009,2000),
// Slots 11..16 = Q,W,E,R,T,Y, Slots 17..21 = A,S,D,F,G.
constexpr int kTotalKeybindEntries = 22;
constexpr KeybindEntrySpec kKeybindSpecs[kTotalKeybindEntries] = {
    {"铲子",   "cfg_key_shovel",  2049},
    {"卡槽1",  "cfg_key_slot_1",  2001},
    {"卡槽2",  "cfg_key_slot_2",  2002},
    {"卡槽3",  "cfg_key_slot_3",  2003},
    {"卡槽4",  "cfg_key_slot_4",  2004},
    {"卡槽5",  "cfg_key_slot_5",  2005},
    {"卡槽6",  "cfg_key_slot_6",  2006},
    {"卡槽7",  "cfg_key_slot_7",  2007},
    {"卡槽8",  "cfg_key_slot_8",  2008},
    {"卡槽9",  "cfg_key_slot_9",  2009},
    {"卡槽10", "cfg_key_slot_10", 2000},
    {"卡槽11", "cfg_key_slot_11", 2033}, // Q
    {"卡槽12", "cfg_key_slot_12", 2039}, // W
    {"卡槽13", "cfg_key_slot_13", 2021}, // E
    {"卡槽14", "cfg_key_slot_14", 2034}, // R
    {"卡槽15", "cfg_key_slot_15", 2036}, // T
    {"卡槽16", "cfg_key_slot_16", 2041}, // Y
    {"卡槽17", "cfg_key_slot_17", 2017}, // A
    {"卡槽18", "cfg_key_slot_18", 2035}, // S
    {"卡槽19", "cfg_key_slot_19", 2020}, // D
    {"卡槽20", "cfg_key_slot_20", 2022}, // F
    {"卡槽21", "cfg_key_slot_21", 2023}, // G
};

int32_t NormalizeHotkeyCode(int32_t code) {
    if (code >= 2104 && code <= 2113) {
        return 2000 + (code - 2104); // Numpad 0..9 -> 0..9
    }
    return code;
}

bool IsBindableHotkeyCode(int32_t code) {
    const int32_t norm = NormalizeHotkeyCode(code);
    if (norm == 2049) return true;                 // Tab
    if (norm >= 2000 && norm <= 2009) return true; // 0..9
    if (norm >= 2017 && norm <= 2042) return true; // A..Z
    return false;
}

std::string KeyCodeToLabel(int32_t code) {
    const int32_t norm = NormalizeHotkeyCode(code);
    if (norm <= 0) return "未绑定";
    if (norm == 2049) return "Tab";
    if (norm >= 2000 && norm <= 2009) {
        char buf[4] = {static_cast<char>('0' + (norm - 2000)), '\0', '\0', '\0'};
        return buf;
    }
    if (norm >= 2017 && norm <= 2042) {
        char buf[4] = {static_cast<char>('A' + (norm - 2017)), '\0', '\0', '\0'};
        return buf;
    }
    return "Key" + std::to_string(norm);
}

// Compact 3x9 Attire grid fits below Adventure Record Crown banner inside left panel.
constexpr int kAttireCols = 3;
constexpr float kAttireStartX = 152.0f;
constexpr float kAttireStepX = 256.0f;
constexpr float kAttireStepY = 78.0f;
constexpr float kAttireCellW = 240.0f;
constexpr float kAttireCellH = 70.0f;

struct LabListLayout {
    int cols;
    float scale;
    float itemW;
    float itemH;
    float startX;
    float stepX;
    float startY;
    float stepY;
    int visibleRows;
};

LabListLayout GetLabListLayout(size_t count) {
    if (count >= 4) {
        return {2, 1.24f, 353.4f, 140.1f, 232.0f, 372.0f, 172.0f, 152.0f, 4};
    }
    return {1, 1.60f, 456.0f, 180.8f, 235.0f, 480.0f, 175.0f, 190.0f, 3};
}

constexpr float kAttireStartY = 216.0f;

constexpr float kLabDetailX = 1040.0f;
constexpr float kLabDetailY = 182.0f;
constexpr float kLabDetailScale = 1.32f;

constexpr float kPanelOpenSec = 0.28f;
constexpr float kPanelCloseSec = 0.18f;
constexpr float kPanelSlidePx = 260.0f;
constexpr int kTabAnimFrames = 13;
constexpr float kTabSlidePx = 60.0f;
constexpr int kDiffSlideFrames = 18;
constexpr int kAttireSlideFrames = 18;
constexpr int kVolIntroFrames = 16;

float EaseOutCubicPanel(float t) {
    t = std::clamp(t, 0.0f, 1.0f);
    const float inv = 1.0f - t;
    return 1.0f - inv * inv * inv;
}

uint32_t QuantizedScaleArgbAlpha(uint32_t argb, int step0to8) {
    if (step0to8 >= 8) return argb;
    if (step0to8 <= 0) return argb & 0x00FFFFFFu;
    const uint32_t baseA = (argb >> 24) & 0xFFu;
    const uint32_t scaledA = (baseA * static_cast<uint32_t>(step0to8)) / 8u;
    return (argb & 0x00FFFFFFu) | (scaledA << 24);
}

std::string ExtractJsonStringField(const std::string& json, const char* key, bool preserveNewlines) {
    if (!key || !*key) return {};
    const std::string needle = std::string("\"") + key + "\"";
    size_t pos = json.find(needle);
    if (pos == std::string::npos) return {};
    pos += needle.size();
    while (pos < json.size() &&
           (json[pos] == ' ' || json[pos] == '\t' || json[pos] == '\r' || json[pos] == '\n')) {
        ++pos;
    }
    if (pos >= json.size() || json[pos] != ':') return {};
    ++pos;
    while (pos < json.size() &&
           (json[pos] == ' ' || json[pos] == '\t' || json[pos] == '\r' || json[pos] == '\n')) {
        ++pos;
    }
    if (pos >= json.size() || json[pos] != '"') return {};
    ++pos;
    std::string out;
    while (pos < json.size()) {
        const char ch = json[pos++];
        if (ch == '\\' && pos < json.size()) {
            const char esc = json[pos++];
            if (esc == 'n') {
                out.push_back(preserveNewlines ? '\n' : ' ');
            } else if (esc == 'r' || esc == 't') {
                out.push_back(' ');
            } else {
                out.push_back(esc);
            }
            continue;
        }
        if (ch == '"') break;
        out.push_back(ch);
    }
    return out;
}

std::vector<std::string> ListJsonFilesInDirPosix(const std::string& dirPath) {
    std::vector<std::string> files;
    if (dirPath.empty()) return files;
    DIR* dir = ::opendir(dirPath.c_str());
    if (!dir) return files;
    while (struct dirent* ent = ::readdir(dir)) {
        if (ent->d_name[0] == '.') continue;
        const std::string name(ent->d_name);
        if (name.size() > 5 && name.compare(name.size() - 5, 5, ".json") == 0) {
            files.push_back(name);
        }
    }
    ::closedir(dir);
    std::sort(files.begin(), files.end());
    return files;
}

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

int TownPanelsUI::GetUiAnimLevel() const {
    if (!saveData_ || !progression_) return 1;
    const int fallback = progression_->GetConfigInt(*saveData_, "cfg_anim_level", 1);
    return std::clamp(progression_->GetConfigInt(*saveData_, "cfg_ui_anim", fallback), 0, 2);
}

void TownPanelsUI::RequestClose() {
    if (activePanel_ == TownPanelKind::None) return;
    if (GetUiAnimLevel() <= 0) {
        Close();
        return;
    }
    if (!panelClosing_) {
        panelClosing_ = true;
        // Start reverse progress smoothly from current panelAnimProgress_
        const float cur = std::clamp(panelAnimProgress_, 0.0f, 1.0f);
        panelAnimElapsed_ = (1.0f - cur) * kPanelCloseSec;
    }
}

bool TownPanelsUI::HandleInteractiveBack() {
    if (activePanel_ == TownPanelKind::None) {
        cardEditMenuOpen_ = false;
        gemEditMenuOpen_ = false;
        cardAttireMenuOpen_ = false;
        shopConfirmOpen_ = false;
        infoEditMenuOpen_ = false;
        waitingKeybindIdx_ = -1;
        return false;
    }
    if (panelClosing_) return true;
    if (waitingKeybindIdx_ >= 0) {
        waitingKeybindIdx_ = -1;
        return true;
    }
    if (cardAttireMenuOpen_ || cardEditMenuOpen_ || gemEditMenuOpen_) {
        cardAttireMenuOpen_ = false;
        cardEditMenuOpen_ = false;
        gemEditMenuOpen_ = false;
        return true;
    }
    if (shopConfirmOpen_) {
        shopConfirmOpen_ = false;
        return true;
    }
    if (editResetConfirmOpen_) {
        editResetConfirmOpen_ = false;
        return true;
    }
    if (infoEditMenuOpen_) {
        infoPreviewStar_ = infoEditOrigStar_;
        infoPreviewShape_ = infoEditOrigShape_;
        infoPreviewSkill_ = infoEditOrigSkill_;
        infoEditMenuOpen_ = false;
        return true;
    }
    RequestClose();
    return true;
}

void TownPanelsUI::TriggerTabSwitchAnim(int oldTab, int newTab) {
    if (oldTab == newTab) return;
    if (GetUiAnimLevel() >= 1 && panelAnimProgress_ >= 0.98f && !panelClosing_) {
        tabAnimTick_ = 0;
        tabAnimDir_ = (newTab > oldTab) ? 1 : -1;
    } else {
        tabAnimTick_ = -1;
    }
}

void TownPanelsUI::BeginTabContentAnim() {
    savedAnimShiftX_ = animShiftX_;
    savedAnimAlpha_ = animAlpha_;
    if (tabAnimTick_ >= 0 && GetUiAnimLevel() >= 1) {
        const float p = static_cast<float>(tabAnimTick_) / static_cast<float>(kTabAnimFrames);
        const float ease = EaseOutCubicPanel(p);
        animShiftX_ += static_cast<float>(tabAnimDir_) * kTabSlidePx * (1.0f - ease);
        animAlpha_ *= ease;
    }
}

void TownPanelsUI::EndTabContentAnim() {
    animShiftX_ = savedAnimShiftX_;
    animAlpha_ = savedAnimAlpha_;
}

void TownPanelsUI::ResetScrollState() {
    scrollY_ = 0.0f;
    scrollTargetY_ = 0.0f;
    scrollTouchDragging_ = false;
    scrollbarDragging_ = false;
}

int TownPanelsUI::QueryCardMaxStar(const std::string& cardId) const {
    if (!progression_ || !saveData_ || cardId.empty()) return 0;
    auto sandboxIt = saveData_->settings.find("showcase_sandbox");
    if (sandboxIt != saveData_->settings.end() && sandboxIt->second) {
        return ProgressionSystem::kMaxCardStarLevel;
    }
    return progression_->GetCardMaxStar(*saveData_, cardId);
}

void TownPanelsUI::RecordCardMaxStar(const std::string& cardId, int star) {
    if (!progression_ || !saveData_ || cardId.empty()) return;
    const int nextMax = std::clamp(std::max(progression_->GetCardMaxStar(*saveData_, cardId), star),
                                   0, ProgressionSystem::kMaxCardStarLevel);
    saveData_->materials["unlocked_star:" + cardId] = nextMax;
    saveData_->pcMeta["pc_card_max_level:" + cardId] = std::to_string(nextMax);
}

int TownPanelsUI::QueryGemMaxLevel(const std::string& gemId) const {
    if (!progression_ || !saveData_ || gemId.empty()) return 0;
    const GemDef* gd = progression_->FindGem(gemId);
    const int cap = gd ? std::max(1, gd->maxLevel) : 15;
    auto sandboxIt = saveData_->settings.find("showcase_sandbox");
    if (sandboxIt != saveData_->settings.end() && sandboxIt->second &&
        progression_->IsGemUnlocked(*saveData_, gemId)) {
        return cap;
    }
    int maxLv = progression_->GetGemMaxLevel(*saveData_, gemId);
    auto metaIt = saveData_->pcMeta.find("pc_gem_max_level:" + gemId);
    if (metaIt != saveData_->pcMeta.end() && !metaIt->second.empty()) {
        char* endPtr = nullptr;
        const long parsed = std::strtol(metaIt->second.c_str(), &endPtr, 10);
        if (endPtr != metaIt->second.c_str()) {
            maxLv = std::max(maxLv, std::clamp(static_cast<int>(parsed), 0, cap));
        }
    }
    return maxLv;
}

void TownPanelsUI::RecordGemMaxLevel(const std::string& gemId, int level) {
    if (!progression_ || !saveData_ || gemId.empty()) return;
    const GemDef* gd = progression_->FindGem(gemId);
    const int cap = gd ? std::max(1, gd->maxLevel) : 15;
    const int nextMax = std::clamp(std::max(QueryGemMaxLevel(gemId), level), 0, cap);
    saveData_->materials["gem_max_lv:" + gemId] = nextMax;
    saveData_->pcMeta["pc_gem_max_level:" + gemId] = std::to_string(nextMax);
}

void TownPanelsUI::OpenCardEditSubMenu(const std::string& cardId) {
    if (!progression_ || !saveData_ || !catalog_) return;
    OwnedCardSave* oc = progression_->FindOwnedCardMutable(*saveData_, cardId);
    if (!oc) return;
    selectedCardId_ = cardId;
    RecordCardMaxStar(cardId, oc->star);
    cardEditMaxStar_ = QueryCardMaxStar(cardId);
    cardEditStar_ = std::clamp(oc->star, 0, cardEditMaxStar_);

    const CardDef* cd = catalog_->FindCard(cardId);
    const int defMaxShape = cd ? std::max(0, static_cast<int>(cd->shapes.size()) - 1) : 0;
    int unlockedMaxShape = std::clamp(std::max(oc->shape, oc->maxShape), 0, defMaxShape);
    auto shapeIt = saveData_->materials.find("unlocked_shape:" + cardId);
    if (shapeIt != saveData_->materials.end()) {
        unlockedMaxShape = std::max(unlockedMaxShape, std::clamp(shapeIt->second, 0, defMaxShape));
    }
    if (unlockedMaxShape > oc->maxShape) {
        oc->maxShape = unlockedMaxShape;
    }
    auto sandboxIt = saveData_->settings.find("showcase_sandbox");
    if (sandboxIt != saveData_->settings.end() && sandboxIt->second) {
        unlockedMaxShape = defMaxShape;
    }
    cardEditMaxShape_ = unlockedMaxShape;
    cardEditShape_ = std::clamp(oc->shape, 0, cardEditMaxShape_);

    int skillCap = std::clamp(saveData_->maxSkillLevel, 0, 8);
    if (sandboxIt != saveData_->settings.end() && sandboxIt->second) {
        skillCap = 8;
    }
    cardEditMaxSkill_ = skillCap;
    cardEditSkill_ = std::clamp(oc->skill, 0, cardEditMaxSkill_);

    gemEditMenuOpen_ = false;
    cardAttireMenuOpen_ = false;
    cardEditMenuOpen_ = true;
}

void TownPanelsUI::OpenGemEditSubMenu(const std::string& gemId) {
    if (!progression_ || !saveData_) return;
    if (!progression_->IsGemUnlocked(*saveData_, gemId)) return;
    const GemDef* gd = progression_->FindGem(gemId);
    if (!gd) return;
    selectedGemId_ = gemId;
    const int curLv = std::clamp(progression_->GetGemLevel(*saveData_, gemId), 0, std::max(1, gd->maxLevel));
    RecordGemMaxLevel(gemId, curLv);
    gemEditMaxLevel_ = QueryGemMaxLevel(gemId);
    gemEditLevel_ = std::clamp(curLv, 0, gemEditMaxLevel_);
    cardEditMenuOpen_ = false;
    cardAttireMenuOpen_ = false;
    gemEditMenuOpen_ = true;
}

void TownPanelsUI::DrawPackageStepButtons(float rowY, const InputState& input, float depth) {
    const float btnXs[4] = {898.0f, 950.0f, 1126.0f, 1178.0f};
    const char* btnSprs[4] = {
        "spr_package_min_btn",
        "spr_package_subtract_btn",
        "spr_package_plus_btn",
        "spr_package_max_btn",
    };
    const char* fallbackLabels[4] = {"0", "-", "+", "MAX"};
    for (int b = 0; b < 4; ++b) {
        const bool hov = Rect{btnXs[b] - 23.0f, rowY - 23.0f, 46.0f, 46.0f}.Contains(input.mouseX, input.mouseY);
        const float sc = hov ? 1.38f : 1.30f;
        if (!sprites_ || !DrawSpr(btnSprs[b], hov ? 1 : 0, btnXs[b], rowY,
                                               sc, sc, 0.0f, ColorRGBA::White(), depth)) {
            DrawCommonButton(btnXs[b], rowY, 0.34f, fallbackLabels[b], hov, false, depth, 14.5);
        }
    }
}

void TownPanelsUI::Open(TownPanelKind kind, const std::string& focusCardId) {
    activePanel_ = kind;
    openAnimTicks_ = 12;
    panelClosing_ = false;
    tabAnimTick_ = -1;
    if (GetUiAnimLevel() >= 1) {
        panelAnimElapsed_ = 0.0f;
        panelAnimProgress_ = 0.0f;
    } else {
        panelAnimElapsed_ = kPanelOpenSec;
        panelAnimProgress_ = 1.0f;
    }
    ResetScrollState();
    cardEditMenuOpen_ = false;
    gemEditMenuOpen_ = false;
    cardAttireMenuOpen_ = false;
    shopConfirmOpen_ = false;
    infoEditMenuOpen_ = false;
    editResetConfirmOpen_ = false;
    configAudioDrag_ = 0;
    configAnimDrag_ = false;
    configAnimDragMoved_ = false;
    waitingKeybindIdx_ = -1;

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
        const int animLvl = GetUiAnimLevel();
        const float pillXs[3] = {753.0f, 879.0f, 1005.0f};
        uiAnimKnobX_ = pillXs[std::clamp(animLvl, 0, 2)];
        uiAnimKnobVel_ = 0.0f;
        uiAnimKnobSpd_ = 0.0f;
        diffAnimTick_ = -1;
        diffAnimFrom_ = (progression_ && saveData_) ? progression_->GetGameDifficulty(*saveData_) : 1;
        configVolIntroTick_ = (animLvl >= 2 && configTab_ == 0) ? 0 : -1;
    }
    if (kind == TownPanelKind::EditMenu) {
        editPendingName_ = (progression_ && saveData_) ? progression_->GetPlayerName(*saveData_) : "Player";
        editPendingAttireId_ = (progression_ && saveData_)
                                   ? progression_->GetEquippedPlayerAttire(*saveData_) : "";
        const auto attires = OwnedPlayerAttireCandidates();
        editAttireCount_ = std::max(1, static_cast<int>(attires.size()));
        editAttireIdx_ = 0;
        for (int i = 0; i < static_cast<int>(attires.size()); ++i) {
            if (attires[static_cast<size_t>(i)] == editPendingAttireId_) {
                editAttireIdx_ = i;
                break;
            }
        }
        editAttireFromIdx_ = editAttireIdx_;
        editAttireAnimTick_ = -1;
    }
    if (kind == TownPanelKind::InfoIsland) {
        infoPreviewStar_ = 0;
        infoPreviewShape_ = 0;
        infoPreviewSkill_ = std::clamp(saveData_ ? saveData_->maxSkillLevel : 0, 0, 8);
        if (!focusCardId.empty() && catalog_) {
            const auto& cards = catalog_->GetCards();
            for (size_t i = 0; i < cards.size(); ++i) {
                if (cards[i].id == focusCardId) {
                    infoTab_ = 0;
                    infoSelectedIdx_ = static_cast<int>(i);
                    if (progression_ && saveData_) {
                        if (const OwnedCardSave* oc = progression_->FindOwnedCard(*saveData_, focusCardId)) {
                            infoPreviewStar_ = std::clamp(oc->star, 0, 16);
                            infoPreviewShape_ = std::clamp(oc->shape, 0, 2);
                            infoPreviewSkill_ = std::clamp(oc->skill, 0, 8);
                        }
                    }
                    break;
                }
            }
        }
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
    panelClosing_ = false;
    panelAnimElapsed_ = 0.0f;
    panelAnimProgress_ = 1.0f;
    tabAnimTick_ = -1;
    animShiftX_ = 0.0f;
    animShiftY_ = 0.0f;
    animAlpha_ = 1.0f;
    ResetScrollState();
    cardEditMenuOpen_ = false;
    gemEditMenuOpen_ = false;
    cardAttireMenuOpen_ = false;
    shopConfirmOpen_ = false;
    infoEditMenuOpen_ = false;
    editResetConfirmOpen_ = false;
    configAudioDrag_ = 0;
    configAnimDrag_ = false;
    configAnimDragMoved_ = false;
    waitingKeybindIdx_ = -1;
}

bool TownPanelsUI::HandleBack() {
    if (activePanel_ == TownPanelKind::None) {
        cardEditMenuOpen_ = false;
        gemEditMenuOpen_ = false;
        cardAttireMenuOpen_ = false;
        shopConfirmOpen_ = false;
        infoEditMenuOpen_ = false;
        waitingKeybindIdx_ = -1;
        return false;
    }
    if (waitingKeybindIdx_ >= 0) {
        waitingKeybindIdx_ = -1;
        return true;
    }
    if (cardAttireMenuOpen_ || cardEditMenuOpen_ || gemEditMenuOpen_) {
        cardAttireMenuOpen_ = false;
        cardEditMenuOpen_ = false;
        gemEditMenuOpen_ = false;
        return true;
    }
    if (shopConfirmOpen_) {
        shopConfirmOpen_ = false;
        return true;
    }
    if (editResetConfirmOpen_) {
        editResetConfirmOpen_ = false;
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
        DrawSpr("spr_option_setting_toggle", on ? 1 : 0, cx, cy,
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

bool TownPanelsUI::DrawSpr(
    const std::string& spriteName,
    int frameIndex,
    float x,
    float y,
    float scaleX,
    float scaleY,
    float rotationRad,
    ColorRGBA color,
    float depth,
    ShaderMode shader,
    float p0,
    float p1,
    float p2,
    float p3,
    float p4
) {
    if (!sprites_ || animAlpha_ <= 0.004f) return false;
    color.a = std::clamp(color.a * animAlpha_, 0.0f, 1.0f);
    if (shader == ShaderMode::ClipRRect) {
        p0 += animShiftX_;
        p1 += animShiftY_;
    }
    return sprites_->DrawSprite(spriteName, frameIndex, x + animShiftX_, y + animShiftY_,
                                scaleX, scaleY, rotationRad, color, depth, shader,
                                p0, p1, p2, p3, p4);
}

bool TownPanelsUI::DrawSprClippedH(
    const std::string& spriteName,
    int frameIndex,
    float x,
    float y,
    float scaleX,
    float scaleY,
    ColorRGBA color,
    float depth,
    float clipLeft,
    float clipRight
) {
    if (!sprites_ || animAlpha_ <= 0.004f || clipRight <= clipLeft + 0.5f) return false;
    const SpriteMeta* sm = sprites_->FindSprite(spriteName);
    if (!sm || sm->frames.empty()) return false;

    const int nFrames = static_cast<int>(sm->frames.size());
    const int idx = ((frameIndex % nFrames) + nFrames) % nFrames;
    const SpriteFrameMeta& fm = sm->frames[static_cast<size_t>(idx)];
    if (fm.w == 0 || fm.h == 0) return false;

    const float ax = std::abs(scaleX);
    const float ay = std::abs(scaleY);
    const float quadW = static_cast<float>(fm.w) * ax;
    const float quadH = static_cast<float>(fm.h) * ay;
    float pivotX = static_cast<float>(sm->originX - fm.trimOffsetX) / static_cast<float>(fm.w);
    float pivotY = static_cast<float>(sm->originY - fm.trimOffsetY) / static_cast<float>(fm.h);
    if (scaleX < 0.0f) pivotX = 1.0f - pivotX;
    if (scaleY < 0.0f) pivotY = 1.0f - pivotY;

    const float quadLeft = x - pivotX * quadW;
    const float quadRight = quadLeft + quadW;
    const float quadTop = y - pivotY * quadH;

    // Completely outside horizontal window: cull without submitting any quad.
    if (quadRight <= clipLeft + 0.5f || quadLeft >= clipRight - 0.5f) {
        return false;
    }
    // Completely inside horizontal window: draw with pure ShaderMode::Normal!
    if (quadLeft >= clipLeft && quadRight <= clipRight) {
        return DrawSpr(spriteName, idx, x, y, scaleX, scaleY, 0.0f, color, depth, ShaderMode::Normal);
    }
    // Straddling window edge: clip tightly to the exact visible slice [visL..visR] x [quadTop..quadTop+quadH].
    const float visL = std::max(clipLeft, quadLeft);
    const float visR = std::min(clipRight, quadRight);
    if (visR <= visL + 0.5f) return false;
    return DrawSpr(spriteName, idx, x, y, scaleX, scaleY, 0.0f, color, depth,
                   ShaderMode::ClipRRect, visL, quadTop - 1.0f, visR - visL, quadH + 2.0f, 0.0f);
}

bool TownPanelsUI::DrawSprStretched(
    const std::string& spriteName,
    int frameIndex,
    float x,
    float y,
    float w,
    float h,
    ColorRGBA color,
    float depth,
    ShaderMode shader,
    float p0,
    float p1,
    float p2,
    float p3,
    float p4
) {
    if (!sprites_ || animAlpha_ <= 0.004f) return false;
    color.a = std::clamp(color.a * animAlpha_, 0.0f, 1.0f);
    if (shader == ShaderMode::ClipRRect) {
        p0 += animShiftX_;
        p1 += animShiftY_;
    }
    return sprites_->DrawSpriteStretched(spriteName, frameIndex, x + animShiftX_, y + animShiftY_,
                                         w, h, color, depth, shader, p0, p1, p2, p3, p4);
}

void TownPanelsUI::DrawTxtStyled(
    const std::string& utf8,
    float x,
    float y,
    double fontSizePx,
    uint32_t argbColor,
    double maxWidthPx,
    TextStyleSpec style,
    float depth,
    bool centerX,
    bool centerY
) {
    if (!text_ || utf8.empty()) return;
    const int step = std::clamp(static_cast<int>(std::lround(animAlpha_ * 8.0f)), 0, 8);
    if (step <= 0) return;
    if (step < 8) {
        argbColor = QuantizedScaleArgbAlpha(argbColor, step);
        if (style.outlineArgb != 0u) style.outlineArgb = QuantizedScaleArgbAlpha(style.outlineArgb, step);
        if (style.shadowArgb != 0u) style.shadowArgb = QuantizedScaleArgbAlpha(style.shadowArgb, step);
    }
    text_->DrawTextStyled(utf8, x + animShiftX_, y + animShiftY_, fontSizePx, argbColor,
                          maxWidthPx, style, depth, centerX, centerY);
}

void TownPanelsUI::DrawTxtAligned(
    const std::string& utf8,
    float x,
    float y,
    double fontSizePx,
    uint32_t argbColor,
    double maxWidthPx,
    TextStyleSpec style,
    float originX,
    float originY,
    float depth
) {
    if (!text_ || utf8.empty()) return;
    const int step = std::clamp(static_cast<int>(std::lround(animAlpha_ * 8.0f)), 0, 8);
    if (step <= 0) return;
    if (step < 8) {
        argbColor = QuantizedScaleArgbAlpha(argbColor, step);
        if (style.outlineArgb != 0u) style.outlineArgb = QuantizedScaleArgbAlpha(style.outlineArgb, step);
        if (style.shadowArgb != 0u) style.shadowArgb = QuantizedScaleArgbAlpha(style.shadowArgb, step);
    }
    text_->DrawTextAligned(utf8, x + animShiftX_, y + animShiftY_, fontSizePx, argbColor,
                           maxWidthPx, style, originX, originY, depth);
}

void TownPanelsUI::DrawCard(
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
) {
    if (!drawCardFn_ || animAlpha_ <= 0.004f) return;
    drawCardFn_(cardId, shape, star, cx + animShiftX_, cy + animShiftY_,
                scale, depth, dimmed, selected, hovered);
}

void TownPanelsUI::DrawRoundedPanel(const Rect& r, uint32_t rgba, float radius, float depth) {
    if (!renderer_ || animAlpha_ <= 0.004f) return;
    const bool isFullscreenBackdrop = (r.x == 0.0f && r.y == 0.0f &&
                                       r.w >= kLogicalWidth - 1.0f && r.h >= kLogicalHeight - 1.0f);
    const float sx = isFullscreenBackdrop ? 0.0f : animShiftX_;
    const float sy = isFullscreenBackdrop ? 0.0f : animShiftY_;
    SpriteDrawCmd cmd{};
    cmd.x = r.x + sx;
    cmd.y = r.y + sy;
    cmd.w = r.w;
    cmd.h = r.h;
    cmd.color = ColorRGBA::FromU32(rgba);
    cmd.color.a = std::clamp(cmd.color.a * animAlpha_, 0.0f, 1.0f);
    cmd.depth = depth;
    cmd.shader = ShaderMode::ClipRRect;
    cmd.param0 = cmd.x;
    cmd.param1 = cmd.y;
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
    bool drew = sprites_ && DrawSpr("spr_common_button", frame, cx, cy,
                                                 animS, animS, 0.0f, ColorRGBA::White(), depth);
    if (!drew) {
        DrawRoundedPanel({cx - 78.0f * animS, cy - 30.0f * animS, 156.0f * animS, 60.0f * animS},
                         hovered ? 0xE89128FFu : 0xCC741AFFu, 14.0f, depth);
    }
    if (text_ && !label.empty()) {
        DrawTxtStyled(label, cx, cy + (pressed ? 1.0f : -1.0f), fontSize,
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
    if (sprites_ && DrawSpr("spr_closemenu_btn", hov ? 1 : 0, cx, cy, sc, sc, 0.0f,
                                         ColorRGBA::White(), depth)) {
        return;
    }
    DrawRoundedPanel({cx - 24.0f, cy - 24.0f, 48.0f, 48.0f}, hov ? 0xE04438FFu : 0xB83227FFu, 24.0f, depth);
    if (text_) {
        DrawTxtStyled("×", cx, cy, 26.0, 0xFFFFFFFFu, 44.0, TextStyleSpec::Button(true), depth - 1.0f, true, true);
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
    if (!sprites_ || !DrawSpr("spr_info_island_scroll_bar", 0, trackX, thumbCy,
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

    // GuiStack panel_anim_step: advance open (0.28s) / close (0.18s) progress
    const int uiAnimLvl = GetUiAnimLevel();
    if (uiAnimLvl <= 0) {
        if (panelClosing_) {
            Close();
            return true;
        }
        panelAnimProgress_ = 1.0f;
        panelAnimElapsed_ = kPanelOpenSec;
        tabAnimTick_ = -1;
        diffAnimTick_ = -1;
        editAttireAnimTick_ = -1;
        configVolIntroTick_ = -1;
    } else {
        const float dur = panelClosing_ ? kPanelCloseSec : kPanelOpenSec;
        panelAnimElapsed_ += 1.0f / 60.0f;
        const float p = std::clamp(panelAnimElapsed_ / dur, 0.0f, 1.0f);
        panelAnimProgress_ = panelClosing_ ? (1.0f - EaseOutCubicPanel(p)) : EaseOutCubicPanel(p);
        if (panelClosing_) {
            if (p >= 1.0f) {
                Close();
            }
            return true;
        }
        if (tabAnimTick_ >= 0) {
            ++tabAnimTick_;
            if (tabAnimTick_ >= kTabAnimFrames) tabAnimTick_ = -1;
        }
        if (uiAnimLvl < 2) {
            diffAnimTick_ = -1;
            editAttireAnimTick_ = -1;
            cardAttireAnimTick_ = -1;
            configVolIntroTick_ = -1;
        } else {
            if (diffAnimTick_ >= 0) {
                ++diffAnimTick_;
                if (diffAnimTick_ >= kDiffSlideFrames) diffAnimTick_ = -1;
            }
            if (editAttireAnimTick_ >= 0) {
                ++editAttireAnimTick_;
                if (editAttireAnimTick_ >= kAttireSlideFrames) editAttireAnimTick_ = -1;
            }
            if (cardAttireAnimTick_ >= 0) {
                ++cardAttireAnimTick_;
                if (cardAttireAnimTick_ >= kAttireSlideFrames) cardAttireAnimTick_ = -1;
            }
            if (configVolIntroTick_ >= 0) {
                ++configVolIntroTick_;
                if (configVolIntroTick_ >= kVolIntroFrames) configVolIntroTick_ = -1;
            }
        }
    }

    // Step ConfigMenu 3-tier ui_anim pill spring / drag envelope every frame
    if (activePanel_ == TownPanelKind::ConfigMenu && configTab_ == 2) {
        const float pillXs[3] = {753.0f, 879.0f, 1005.0f};
        const float targetX = pillXs[std::clamp(uiAnimLvl, 0, 2)];
        if (uiAnimLvl <= 0) {
            uiAnimKnobX_ = targetX;
            uiAnimKnobVel_ = 0.0f;
            uiAnimKnobSpd_ = 0.0f;
        } else if (!configAnimDrag_) {
            const float prevX = uiAnimKnobX_;
            const float dx = targetX - uiAnimKnobX_;
            uiAnimKnobVel_ = uiAnimKnobVel_ * 0.62f + dx * 0.28f;
            uiAnimKnobX_ += uiAnimKnobVel_;
            if (std::fabs(targetX - uiAnimKnobX_) < 0.35f && std::fabs(uiAnimKnobVel_) < 0.35f) {
                uiAnimKnobX_ = targetX;
                uiAnimKnobVel_ = 0.0f;
            }
            const float instSpd = std::clamp(std::fabs(uiAnimKnobX_ - prevX) / 22.0f, 0.0f, 1.0f);
            uiAnimKnobSpd_ = uiAnimKnobSpd_ * 0.72f + instSpd * 0.28f;
        }
    }

    // Upstream obj_package_bg/Mouse_54.gml: right-clicking a card jumps to Info Island,
    // and right-clicking an unlocked gem opens obj_gem_edit_menu.
    if (input.rightPressed && activePanel_ == TownPanelKind::Package &&
        !cardEditMenuOpen_ && !gemEditMenuOpen_ && !cardAttireMenuOpen_ &&
        saveData_ && catalog_ && progression_) {
        if (pkgLeftTab_ == 0) {
            const char* slots[3] = {"main_weapon", "secondary_weapon", "super_weapon"};
            for (int i = 0; i < 3; ++i) {
                const float wy = 200.0f + static_cast<float>(i) * 210.0f;
                for (int j = 0; j < 3; ++j) {
                    const float gx = 340.0f + static_cast<float>(j) * 160.0f;
                    const float gy = wy + 104.0f;
                    if (Rect{gx - 55.0f, gy - 55.0f, 110.0f, 110.0f}.Contains(input.mouseX, input.mouseY)) {
                        const std::string eqG = progression_->GetEquippedWeaponGemAtSlot(*saveData_, slots[i], j);
                        if (!eqG.empty() && progression_->IsGemUnlocked(*saveData_, eqG)) {
                            PlayClick();
                            OpenGemEditSubMenu(eqG);
                            return true;
                        }
                    }
                }
            }
        }
        const Rect rightGridArea{985.0f, 138.0f, 765.0f, 650.0f};
        if (pkgRightTab_ == 0 && rightGridArea.Contains(input.mouseX, input.mouseY)) {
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
                        PlayClick();
                        Open(TownPanelKind::InfoIsland, cid);
                    } else {
                        PlayClick(0.60f);
                        if (toastFn_) {
                            toastFn_("解锁方式：" + progression_->GetCardUnlockLocation(cid));
                        }
                    }
                    return true;
                }
            }
        } else if (pkgRightTab_ == 1 && rightGridArea.Contains(input.mouseX, input.mouseY)) {
            const auto& weapons = progression_->GetWeapons();
            const auto& gems = progression_->GetGems();
            const size_t total = weapons.size() + gems.size();
            for (size_t i = weapons.size(); i < total; ++i) {
                const int col = static_cast<int>(i) % 2;
                const int row = static_cast<int>(i) / 2;
                const Rect cell{1002.0f + static_cast<float>(col) * 372.0f,
                                154.0f + static_cast<float>(row) * 86.0f - scrollY_,
                                356.0f, 78.0f};
                if (cell.y < 115.0f || cell.y > 785.0f) continue;
                if (cell.Contains(input.mouseX, input.mouseY)) {
                    const auto& g = gems[i - weapons.size()];
                    if (progression_->IsGemUnlocked(*saveData_, g.id)) {
                        PlayClick();
                        OpenGemEditSubMenu(g.id);
                        return true;
                    }
                }
            }
        }
    }

    // Keybind capture mode in ConfigMenu -> Controls tab (ESC or right-click cancels waiting)
    if (activePanel_ == TownPanelKind::ConfigMenu && configTab_ == 1 &&
        waitingKeybindIdx_ >= 0 && waitingKeybindIdx_ < kTotalKeybindEntries &&
        saveData_ && progression_) {
        if (input.rightPressed || input.lastKeyCode == kKeyEsc) {
            waitingKeybindIdx_ = -1;
            PlayClick(0.75f);
            return true;
        }
        if (input.lastKeyCode > 0) {
            const int32_t normCode = NormalizeHotkeyCode(input.lastKeyCode);
            if (!IsBindableHotkeyCode(normCode)) {
                PlayClick(0.60f);
                if (toastFn_) toastFn_("该按键为系统保留键，请按 Tab / 0-9 / A-Z 改键（ESC 取消）");
                return true;
            }
            const auto& curSpec = kKeybindSpecs[waitingKeybindIdx_];
            const int32_t prevCode = NormalizeHotkeyCode(
                progression_->GetConfigInt(*saveData_, curSpec.cfgKey, curSpec.defaultCode));
            for (int k = 0; k < kTotalKeybindEntries; ++k) {
                if (k == waitingKeybindIdx_) continue;
                const int32_t otherCode = NormalizeHotkeyCode(
                    progression_->GetConfigInt(*saveData_, kKeybindSpecs[k].cfgKey, kKeybindSpecs[k].defaultCode));
                if (otherCode == normCode) {
                    progression_->SetConfigInt(*saveData_, kKeybindSpecs[k].cfgKey, prevCode);
                }
            }
            progression_->SetConfigInt(*saveData_, curSpec.cfgKey, normCode);
            waitingKeybindIdx_ = -1;
            NotifySaveChanged();
            NotifyConfigChanged();
            PlayClick(0.90f);
            return true;
        }
    }

    if (input.rightPressed || input.lastKeyCode == kKeyEsc) {
        PlayClick(0.75f);
        HandleInteractiveBack();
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

    const float pnlO = (GetUiAnimLevel() >= 1) ? std::clamp(panelAnimProgress_, 0.0f, 1.0f) : 1.0f;
    animShiftX_ = 0.0f;
    animShiftY_ = (1.0f - pnlO) * kPanelSlidePx;
    animAlpha_ = pnlO;

    // Deep 84% dimmed full-screen modal backdrop scaled by GuiStack ui_anim_alpha
    SpriteDrawCmd veil{};
    veil.x = 0.0f;
    veil.y = 0.0f;
    veil.w = kLogicalWidth;
    veil.h = kLogicalHeight;
    veil.color = {0.02f, 0.02f, 0.03f, 0.84f * pnlO};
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

    animShiftX_ = 0.0f;
    animShiftY_ = 0.0f;
    animAlpha_ = 1.0f;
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
    cardAttireFromIdx_ = cardAttireIdx_;
    cardAttireAnimTick_ = -1;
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
            const int n = static_cast<int>(candidates.size());
            cardAttireFromIdx_ = cardAttireIdx_;
            cardAttireIdx_ = (cardAttireIdx_ - 1 + n) % n;
            cardAttirePendingId_ = candidates[static_cast<size_t>(cardAttireIdx_)];
            cardAttireAnimDir_ = -1;
            cardAttireAnimTick_ = (GetUiAnimLevel() >= 2 && n > 1) ? 0 : -1;
            PlayClick();
            return;
        }
        if (rightBtn.Contains(input.mouseX, input.mouseY)) {
            const int n = static_cast<int>(candidates.size());
            cardAttireFromIdx_ = cardAttireIdx_;
            cardAttireIdx_ = (cardAttireIdx_ + 1) % n;
            cardAttirePendingId_ = candidates[static_cast<size_t>(cardAttireIdx_)];
            cardAttireAnimDir_ = 1;
            cardAttireAnimTick_ = (GetUiAnimLevel() >= 2 && n > 1) ? 0 : -1;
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
        const Rect attireBtn{674.0f, 566.0f, 104.0f, 40.0f};
        const Rect craftBtn{674.0f, 614.0f, 104.0f, 40.0f};
        const Rect okBtn{744.0f, 668.0f, 132.0f, 56.0f};
        const Rect applyAllBtn{894.0f, 668.0f, 132.0f, 56.0f};
        const Rect cancelBtn{1044.0f, 668.0f, 132.0f, 56.0f};
        if (HitCloseButton(1245.0f, 352.0f, input) ||
            cancelBtn.Contains(input.mouseX, input.mouseY) ||
            !panel.Contains(input.mouseX, input.mouseY)) {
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
            craftTab_ = 0;
            Open(TownPanelKind::Craft, selectedCardId_);
            return;
        }

        const float rowYs[3] = {452.0f, 524.0f, 596.0f};
        const float btnXs[4] = {898.0f, 950.0f, 1126.0f, 1178.0f};
        for (int row = 0; row < 3; ++row) {
            for (int b = 0; b < 4; ++b) {
                if (!Rect{btnXs[b] - 24.0f, rowYs[row] - 24.0f, 48.0f, 48.0f}.Contains(input.mouseX, input.mouseY)) {
                    continue;
                }
                if (row == 0) {
                    if (b == 0) cardEditStar_ = 0;
                    else if (b == 1) cardEditStar_ = std::max(0, cardEditStar_ - 1);
                    else if (b == 2) cardEditStar_ = std::min(cardEditMaxStar_, cardEditStar_ + 1);
                    else cardEditStar_ = cardEditMaxStar_;
                } else if (row == 1) {
                    if (b == 0) cardEditShape_ = 0;
                    else if (b == 1) cardEditShape_ = std::max(0, cardEditShape_ - 1);
                    else if (b == 2) cardEditShape_ = std::min(cardEditMaxShape_, cardEditShape_ + 1);
                    else cardEditShape_ = cardEditMaxShape_;
                } else {
                    if (b == 0) cardEditSkill_ = 0;
                    else if (b == 1) cardEditSkill_ = std::max(0, cardEditSkill_ - 1);
                    else if (b == 2) cardEditSkill_ = std::min(cardEditMaxSkill_, cardEditSkill_ + 1);
                    else cardEditSkill_ = cardEditMaxSkill_;
                }
                PlayClick();
                return;
            }
        }

        auto applyCardEdits = [&](const std::string& cid, int wantStar, int wantShape, int wantSkill) {
            RecordCardMaxStar(cid, wantStar);
            const int maxStar = QueryCardMaxStar(cid);
            progression_->SetCardStar(*saveData_, cid, std::clamp(wantStar, 0, maxStar), *catalog_);

            const CardDef* cd = catalog_->FindCard(cid);
            const int defMaxShape = cd ? std::max(0, static_cast<int>(cd->shapes.size()) - 1) : 0;
            OwnedCardSave* oc = progression_->FindOwnedCardMutable(*saveData_, cid);
            int maxShape = oc ? std::clamp(oc->maxShape, 0, defMaxShape) : 0;
            auto sbIt = saveData_->settings.find("showcase_sandbox");
            if (sbIt != saveData_->settings.end() && sbIt->second) {
                maxShape = defMaxShape;
            }
            progression_->SetCardShape(*saveData_, cid, std::clamp(wantShape, 0, maxShape), *catalog_);
            progression_->SetCardSkillLevel(*saveData_, cid, std::clamp(wantSkill, 0, cardEditMaxSkill_), *catalog_);
        };

        if (okBtn.Contains(input.mouseX, input.mouseY)) {
            applyCardEdits(selectedCardId_, cardEditStar_, cardEditShape_, cardEditSkill_);
            NotifySaveChanged();
            PlayClick(0.90f);
            if (toastFn_) {
                const CardDef* cd = catalog_->FindCard(selectedCardId_);
                const std::string nm = (cd && !cd->GetShape(cardEditShape_).name.empty())
                    ? cd->GetShape(cardEditShape_).name : selectedCardId_;
                toastFn_("已应用卡片调整：" + nm + "（★" + std::to_string(cardEditStar_) +
                         " · " + std::to_string(cardEditShape_) + "转 · 技能 Lv." +
                         std::to_string(cardEditSkill_) + "）");
            }
            cardEditMenuOpen_ = false;
            return;
        }
        if (applyAllBtn.Contains(input.mouseX, input.mouseY)) {
            std::vector<std::string> ownedIds;
            ownedIds.reserve(saveData_->cards.size());
            for (const auto& oc : saveData_->cards) {
                ownedIds.push_back(oc.id);
            }
            for (const auto& cid : ownedIds) {
                applyCardEdits(cid, cardEditStar_, cardEditShape_, cardEditSkill_);
            }
            NotifySaveChanged();
            PlayClick(0.90f);
            if (toastFn_) {
                toastFn_("已对全部已拥有卡片应用星级/转职/技能调整（上限自动保留）");
            }
            cardEditMenuOpen_ = false;
            return;
        }
        return;
    }
    if (gemEditMenuOpen_) {
        if (!input.leftPressed) return;
        const Rect panel{639.0f, 330.0f, 642.0f, 420.0f};
        const Rect craftBtn{674.0f, 602.0f, 104.0f, 40.0f};
        const Rect okBtn{744.0f, 668.0f, 132.0f, 56.0f};
        const Rect applyAllBtn{894.0f, 668.0f, 132.0f, 56.0f};
        const Rect cancelBtn{1044.0f, 668.0f, 132.0f, 56.0f};
        if (HitCloseButton(1245.0f, 352.0f, input) ||
            cancelBtn.Contains(input.mouseX, input.mouseY) ||
            !panel.Contains(input.mouseX, input.mouseY)) {
            PlayClick(0.70f);
            gemEditMenuOpen_ = false;
            return;
        }
        if (craftBtn.Contains(input.mouseX, input.mouseY)) {
            PlayClick();
            gemEditMenuOpen_ = false;
            craftTab_ = 1;
            Open(TownPanelKind::Craft);
            return;
        }
        const float btnXs[4] = {898.0f, 950.0f, 1126.0f, 1178.0f};
        for (int b = 0; b < 4; ++b) {
            if (!Rect{btnXs[b] - 24.0f, 456.0f - 24.0f, 48.0f, 48.0f}.Contains(input.mouseX, input.mouseY)) {
                continue;
            }
            if (b == 0) gemEditLevel_ = 0;
            else if (b == 1) gemEditLevel_ = std::max(0, gemEditLevel_ - 1);
            else if (b == 2) gemEditLevel_ = std::min(gemEditMaxLevel_, gemEditLevel_ + 1);
            else gemEditLevel_ = gemEditMaxLevel_;
            PlayClick();
            return;
        }
        if (okBtn.Contains(input.mouseX, input.mouseY)) {
            RecordGemMaxLevel(selectedGemId_, gemEditMaxLevel_);
            progression_->SetGemLevel(*saveData_, selectedGemId_, std::clamp(gemEditLevel_, 0, gemEditMaxLevel_));
            NotifySaveChanged();
            PlayClick(0.90f);
            if (toastFn_) {
                const GemDef* gd = progression_->FindGem(selectedGemId_);
                toastFn_("已调整宝石星级：" + (gd ? gd->name : selectedGemId_) +
                         " Lv." + std::to_string(gemEditLevel_) + "/" + std::to_string(gemEditMaxLevel_));
            }
            gemEditMenuOpen_ = false;
            return;
        }
        if (applyAllBtn.Contains(input.mouseX, input.mouseY)) {
            for (const auto& gd : progression_->GetGems()) {
                if (!progression_->IsGemUnlocked(*saveData_, gd.id)) continue;
                const int maxLv = QueryGemMaxLevel(gd.id);
                RecordGemMaxLevel(gd.id, maxLv);
                progression_->SetGemLevel(*saveData_, gd.id, std::clamp(gemEditLevel_, 0, maxLv));
            }
            NotifySaveChanged();
            PlayClick(0.90f);
            if (toastFn_) {
                toastFn_("已对全部已解锁宝石应用星级调整（最高星级上限保留）");
            }
            gemEditMenuOpen_ = false;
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
        RequestClose();
        return;
    }

    // Left panel 3 sub-tabs (y=86)
    const float leftTabXs[3] = {210.0f, 360.0f, 510.0f};
    for (int i = 0; i < 3; ++i) {
        if (Rect{leftTabXs[i] - 70.0f, 56.0f, 140.0f, 60.0f}.Contains(input.mouseX, input.mouseY)) {
            TriggerTabSwitchAnim(pkgLeftTab_, i);
            pkgLeftTab_ = i;
            PlayClick();
            return;
        }
    }

    // Right panel 3 sub-tabs (y=86)
    const float rightTabXs[3] = {1080.0f, 1310.0f, 1540.0f};
    for (int i = 0; i < 3; ++i) {
        if (Rect{rightTabXs[i] - 108.0f, 56.0f, 216.0f, 60.0f}.Contains(input.mouseX, input.mouseY)) {
            TriggerTabSwitchAnim(pkgRightTab_, i);
            pkgRightTab_ = i;
            ResetScrollState();
            PlayClick();
            return;
        }
    }

    // Left Tab 0: Select active weapon slot / 3 gem sockets / open gem star edit
    if (pkgLeftTab_ == 0) {
        std::string focusGemId = progression_->GetEquippedWeaponGemAtSlot(*saveData_, selectedWeaponSlot_, selectedGemSocket_);
        if (focusGemId.empty()) focusGemId = selectedGemId_;
        if (!focusGemId.empty() && progression_->IsGemUnlocked(*saveData_, focusGemId) &&
            Rect{786.0f, 820.0f, 118.0f, 32.0f}.Contains(input.mouseX, input.mouseY)) {
            PlayClick();
            OpenGemEditSubMenu(focusGemId);
            return;
        }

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
                    if (!curGem.empty()) selectedGemId_ = curGem;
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
                ResetScrollState();
                PlayClick();
                if (toastFn_) toastFn_(std::string("已选中【") + WeaponSlotLabel(slots[i]) + "】槽位，点击右侧武器/宝石即可装配");
                return;
            }
        }
    } else if (pkgLeftTab_ == 2) {
        // Attire grid on left panel (compact 3x9 grid showing all 26 attires)
        const auto& attires = progression_->GetAttires();
        const std::string curPlayerAttire = progression_->GetEquippedPlayerAttire(*saveData_);
        for (size_t i = 0; i < attires.size(); ++i) {
            const int c = static_cast<int>(i) % kAttireCols;
            const int r = static_cast<int>(i) / kAttireCols;
            const Rect cell{kAttireStartX + static_cast<float>(c) * kAttireStepX,
                            kAttireStartY + static_cast<float>(r) * kAttireStepY,
                            kAttireCellW, kAttireCellH};
            if (cell.Contains(input.mouseX, input.mouseY)) {
                const auto& ad = attires[i];
                if (!progression_->IsAttireUnlocked(*saveData_, ad.id)) {
                    PlayClick(0.60f);
                    if (toastFn_) toastFn_("该时装尚未解锁，请前往美味商城或营地商店获取！");
                    return;
                }
                if (ad.IsPlayerAttire()) {
                    const bool wasEq = (curPlayerAttire == ad.id);
                    progression_->EquipPlayerAttire(*saveData_, wasEq ? "" : ad.id);
                    if (toastFn_) toastFn_(wasEq ? ("已卸下角色时装：" + ad.name) : ("已穿戴角色时装：" + ad.name));
                } else {
                    const OwnedCardSave* oc = progression_->FindOwnedCard(*saveData_, ad.targetCard);
                    if (!oc) {
                        PlayClick(0.60f);
                        if (toastFn_) toastFn_("请先解锁对应卡片后再穿戴皮肤！");
                        return;
                    }
                    const bool wasEq = (oc->attireId == ad.numericId);
                    progression_->EquipCardAttire(*saveData_, ad.targetCard, wasEq ? "" : ad.id);
                    selectedCardId_ = ad.targetCard;
                    if (toastFn_) toastFn_(wasEq ? ("已卸下卡片皮肤：" + ad.name) : ("已为卡片穿戴专属皮肤：" + ad.name));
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
                        PlayClick();
                        OpenCardEditSubMenu(cid);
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
                    if (!progression_->IsWeaponUnlocked(*saveData_, w.id)) {
                        PlayClick(0.60f);
                        if (toastFn_) toastFn_("该武器尚未解锁，可通过通关章节或美味商城获取！");
                        return;
                    }
                    if (progression_->GetEquippedWeaponInSlot(*saveData_, w.slot) == w.id) {
                        progression_->EquipWeapon(*saveData_, "none:" + w.slot);
                        if (toastFn_) toastFn_("已卸下武器：" + w.name);
                    } else {
                        progression_->EquipWeapon(*saveData_, w.id);
                        selectedWeaponSlot_ = w.slot;
                        if (toastFn_) toastFn_("已装备武器：" + w.name);
                    }
                } else {
                    const auto& g = gems[i - weapons.size()];
                    selectedGemId_ = g.id;
                    if (!progression_->IsGemUnlocked(*saveData_, g.id)) {
                        PlayClick(0.60f);
                        if (toastFn_) toastFn_("该宝石尚未解锁，可通过通关奖励、强化屋合成或商城获取！");
                        return;
                    }
                    const Rect editPill{cell.x + 282.0f, cell.y + 21.0f, 62.0f, 36.0f};
                    if (editPill.Contains(input.mouseX, input.mouseY)) {
                        PlayClick();
                        OpenGemEditSubMenu(g.id);
                        return;
                    }
                    const int targetSocket = std::clamp(selectedGemSocket_, 0, 2);
                    const bool sameInSocket =
                        (progression_->GetEquippedWeaponGemAtSlot(*saveData_, g.slot, targetSocket) == g.id);
                    if (sameInSocket) {
                        progression_->EquipWeaponGemAtSlot(*saveData_, g.slot, targetSocket, "");
                        if (toastFn_) toastFn_("已卸下宝石：" + g.name);
                    } else {
                        progression_->EquipWeaponGemAtSlot(*saveData_, g.slot, targetSocket, g.id);
                        selectedWeaponSlot_ = g.slot;
                        selectedGemSocket_ = (targetSocket + 1) % 3;
                        progression_->EquipCardGem(*saveData_, selectedCardId_, g.id);
                        if (toastFn_) {
                            toastFn_("已镶嵌宝石：" + g.name + " → " + WeaponSlotLabel(g.slot) +
                                     " #" + std::to_string(targetSocket + 1));
                        }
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
    if (!saveData_ || !catalog_ || !progression_) return;

    if (sprites_) {
        DrawSpr("spr_package_bg_2", 0, 530.0f, 540.0f, 0.9f, 0.9f, 0.0f, ColorRGBA::White(), -320.0f);
        DrawSpr("spr_package_bg", 0, 1380.0f, 540.0f, 1.8f, 1.8f, 0.0f, ColorRGBA::White(), -320.0f);

        // Left 3 sub-tabs
        const char* leftSprs[3] = {"spr_packageselect_btn_3", "spr_packageselect_btn_4", "spr_packageselect_btn_6"};
        const float leftXs[3] = {210.0f, 360.0f, 510.0f};
        for (int i = 0; i < 3; ++i) {
            DrawSpr(leftSprs[i], pkgLeftTab_ == i ? 1 : 0, leftXs[i], 86.0f, 1.8f, 1.8f, 0.0f,
                                 ColorRGBA::White(), -325.0f);
        }

        // Right 3 sub-tabs
        const char* rightSprs[3] = {"spr_packageselect_btn_1", "spr_packageselect_btn_2", "spr_packageselect_btn_5"};
        const float rightXs[3] = {1080.0f, 1310.0f, 1540.0f};
        for (int i = 0; i < 3; ++i) {
            DrawSpr(rightSprs[i], pkgRightTab_ == i ? 1 : 0, rightXs[i], 86.0f, 1.8f, 1.8f, 0.0f,
                                 ColorRGBA::White(), -325.0f);
        }
    }

    // ---- Left Panel Content ----
    BeginTabContentAnim();
    if (pkgLeftTab_ == 0) {
        const char* slots[3] = {"main_weapon", "secondary_weapon", "super_weapon"};
        for (int i = 0; i < 3; ++i) {
            const float wy = 200.0f + static_cast<float>(i) * 210.0f;
            if (text_) {
                DrawTxtAligned(WeaponSlotLabel(slots[i]), 158.0f, wy - 4.0f, 21.0,
                                       0xFFFFE082u, 230.0, TextStyleSpec::Button(false),
                                       0.0f, 0.5f, -328.0f);
            }
            if (sprites_) {
                DrawSpr("spr_package_weapon_bg", 0, 210.0f, wy + 42.0f, 1.25f, 1.25f, 0.0f,
                                     ColorRGBA::White(), -326.0f);
            }
            const std::string eqW = progression_->GetEquippedWeaponInSlot(*saveData_, slots[i]);
            const WeaponDef* wdef = progression_->FindWeapon(eqW);
            if (wdef && sprites_) {
                DrawSpr(wdef->icon, 0, 210.0f, wy + 42.0f, 1.05f, 1.05f, 0.0f,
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
                    DrawSpr("spr_package_gem_bg", 0, gx, gy, 0.78f, 0.78f, 0.0f,
                                         ColorRGBA::White(), -326.0f);
                    if (gdef) {
                        DrawSpr(gdef->icon, 0, gx, gy, 0.74f, 0.74f, 0.0f,
                                             ColorRGBA::White(), -328.0f);
                        const int gemLv = progression_->GetGemLevel(*saveData_, gdef->id);
                        if (gemLv > 0) {
                            DrawSpr("spr_star_slot", std::clamp(gemLv - 1, 0, 15),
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
            const bool gemUnlocked = progression_->IsGemUnlocked(*saveData_, fg->id);
            const int gemLv = gemUnlocked ? progression_->GetGemLevel(*saveData_, fg->id) : 0;
            const int gemMaxLv = gemUnlocked ? QueryGemMaxLevel(fg->id) : fg->maxLevel;
            const auto statLines = progression_->GetGemStatLines(*saveData_, fg->id, gemLv);
            DrawRoundedPanel({146.0f, 812.0f, 772.0f, 116.0f}, 0x2A1B10E6u, 14.0f, -323.0f);
            if (text_) {
                char gemTitle[160];
                if (gemUnlocked) {
                    std::snprintf(gemTitle, sizeof(gemTitle), "%s  Lv.%d/%d（上限 %d） · 当前星级数值",
                                  fg->name.c_str(), gemLv, fg->maxLevel, gemMaxLv);
                } else {
                    std::snprintf(gemTitle, sizeof(gemTitle), "%s  [未解锁] · 预览数值", fg->name.c_str());
                }
                DrawTxtAligned(gemTitle, 162.0f, 834.0f, 17.5, 0xFFFFE58Au, 610.0,
                                       TextStyleSpec::Button(false), 0.0f, 0.5f, -328.0f);
                for (size_t k = 0; k < statLines.size() && k < 4; ++k) {
                    const float statX = (k % 2 == 0) ? 162.0f : 542.0f;
                    const float statY = 866.0f + static_cast<float>(k / 2) * 30.0f;
                    DrawTxtAligned(statLines[k], statX, statY, 15.5, 0xFFF5EFE3u, 372.0,
                                           TextStyleSpec::Body(false), 0.0f, 0.5f, -328.0f);
                }
            }
            if (gemUnlocked) {
                const Rect editBtn{786.0f, 820.0f, 118.0f, 32.0f};
                const bool editHov = editBtn.Contains(input.mouseX, input.mouseY);
                DrawCommonButton(editBtn.CenterX(), editBtn.CenterY(), 0.56f, "编辑星级",
                                 editHov, false, -329.0f, 15.0);
            }
        }
    } else if (pkgLeftTab_ == 1 && text_) {
        DrawRoundedPanel({146.0f, 152.0f, 766.0f, 770.0f}, 0x23170EDCu, 20.0f, -323.0f);
        const std::string eqAttireId = progression_->GetEquippedPlayerAttire(*saveData_);
        const AttireDef* eqAttireDef = progression_->FindAttire(eqAttireId);
        const std::string avatarSpr = (eqAttireDef && !eqAttireDef->icon.empty())
            ? eqAttireDef->icon
            : std::string("spr_player_character_icon");
        if (sprites_) {
            DrawSprStretched(avatarSpr, 0, 185.0f, 178.0f, 118.0f, 118.0f,
                             ColorRGBA::White(), -326.0f,
                             ShaderMode::ClipRRect, 185.0f, 178.0f, 118.0f, 118.0f, 59.0f);
        }
        char profHeader[160];
        std::snprintf(profHeader, sizeof(profHeader), "%s   ·   等级：%d",
                      progression_->GetPlayerName(*saveData_).c_str(), saveData_->playerLevel);
        DrawTxtStyled(profHeader, 332.0f, 194.0f, 26.0, 0xFFFFE484u, 550.0, TextStyleSpec::Title(false), -328.0f);

        char curLine[196];
        std::snprintf(curLine, sizeof(curLine),
                      "最大技能等级：%d 级   |   出战卡槽数：%d 格\n金币：%d   |   营地补给币：%d",
                      saveData_->maxSkillLevel,
                      progression_->GetMaxDeckSlots(*saveData_),
                      saveData_->gold, saveData_->campCurrency);
        DrawTxtStyled(curLine, 332.0f, 238.0f, 19.5, 0xFFF5EFE4u, 550.0, TextStyleSpec::Body(false), -328.0f);

        const CookbookBonuses cb = progression_->ComputeCookbookBonuses(*saveData_);
        const char* shovelCn = "普通铁铲";
        switch (progression_->GetShovelLevel(*saveData_)) {
            case ShovelLevel::Copper: shovelCn = "铜铲"; break;
            case ShovelLevel::Silver: shovelCn = "银铲"; break;
            case ShovelLevel::Gold:   shovelCn = "金铲"; break;
            case ShovelLevel::Normal:
            default:                  shovelCn = "普通铁铲"; break;
        }
        const std::string attireCn = eqAttireDef ? eqAttireDef->name : std::string("无（默认冒险装）");
        char statsBlock[420];
        std::snprintf(statsBlock, sizeof(statsBlock),
                      "已解锁防御卡片：%zu / %zu 张   |   已通关地图节点：%zu 关\n"
                      "已装配食神谱佳肴：%d 道（攻击 ×%.2f · 生命 ×%.2f · 火苗 ×%.2f）\n"
                      "当前角色时装：%s\n"
                      "铲子：%s（回收 %.0f%%）   |   游戏难度：%s",
                      saveData_->cards.size(), catalog_->GetCards().size(),
                      saveData_->clearedLevels.size(),
                      cb.equippedCount, cb.attackMultiplier, cb.hpMultiplier, cb.flameMultiplier,
                      attireCn.c_str(),
                      shovelCn,
                      progression_->GetShovelFlameRecoveryRatio(*saveData_) * 100.0f,
                      progression_->GetDifficultyName(progression_->GetGameDifficulty(*saveData_)).c_str());
        DrawTxtStyled(statsBlock, 182.0f, 326.0f, 19.5, 0xFFEAE3D5u, 700.0, TextStyleSpec::Body(false), -328.0f);

        // Live animated 1.6x protagonist + equipped main weapon showcase (0..7 idle frames at 6 ticks/frame)
        DrawRoundedPanel({176.0f, 548.0f, 706.0f, 350.0f}, 0x1A110AE6u, 16.0f, -325.0f);
        const int idleFrame = static_cast<int>((appTick / 6u) % 8u);
        std::string bodySpr = "spr_player_character";
        if (eqAttireDef && !eqAttireDef->sprites.empty() && !eqAttireDef->sprites[0].empty()) {
            bodySpr = eqAttireDef->sprites[0];
        }
        const std::string eqMainId = progression_->GetEquippedWeaponInSlot(*saveData_, "main_weapon");
        const std::string eqSecId = progression_->GetEquippedWeaponInSlot(*saveData_, "secondary_weapon");
        const std::string eqSupId = progression_->GetEquippedWeaponInSlot(*saveData_, "super_weapon");
        const WeaponDef* mainWd = progression_->FindWeapon(eqMainId);
        const WeaponDef* secWd = progression_->FindWeapon(eqSecId);
        const WeaponDef* supWd = progression_->FindWeapon(eqSupId);
        if (sprites_) {
            const float showX = 316.0f;
            const float showY = 852.0f;
            DrawSpr(bodySpr, idleFrame, showX, showY, 1.6f, 1.6f, 0.0f, ColorRGBA::White(), -327.0f);
            if (!eqMainId.empty()) {
                const std::string weaponBattleSpr = "spr_" + eqMainId;
                if (sprites_->FindSprite(weaponBattleSpr) != nullptr) {
                    const float wScale = (eqMainId == "ice_gun") ? 1.8f : 1.6f;
                    const float wOffY = (eqMainId == "ice_gun") ? -110.0f : -100.0f;
                    DrawSpr(weaponBattleSpr, idleFrame, showX - 10.0f, showY + wOffY,
                            wScale, wScale, 0.0f, ColorRGBA::White(), -328.0f);
                }
            }
        }
        DrawTxtStyled("战场角色与当前武器出战预览", 448.0f, 574.0f, 20.5, 0xFFFFE382u,
                      410.0, TextStyleSpec::Button(false), -328.0f);
        char equipLines[320];
        std::snprintf(equipLines, sizeof(equipLines),
                      "主武器：%s\n副武器：%s\n超级武器：%s\n（前往左侧第1页签可自由更换武器与宝石）",
                      mainWd ? mainWd->name.c_str() : "未装备",
                      secWd ? secWd->name.c_str() : "未装备",
                      supWd ? supWd->name.c_str() : "未装备");
        DrawTxtStyled(equipLines, 448.0f, 622.0f, 18.5, 0xFFF5EFE3u, 416.0,
                      TextStyleSpec::Body(false), -328.0f);
    } else if (pkgLeftTab_ == 2) {
        // Upstream obj_package_bg/Draw_0.gml:113-128: Adventure Record Magic Tower Crown Medal
        // Priority: saveData_->pcMeta["pc_player_crown_version"], fallback to "3.2.0" if tower_cake_35_3 cleared.
        std::string crownVer;
        auto crownIt = saveData_->pcMeta.find("pc_player_crown_version");
        if (crownIt != saveData_->pcMeta.end() && !crownIt->second.empty() &&
            crownIt->second != "0.0.0" && crownIt->second != "none") {
            crownVer = crownIt->second;
        }
        const bool hasTowerCrown = !crownVer.empty() || (saveData_->clearedLevels.count("tower_cake_35_3") > 0);
        if (crownVer.empty() && hasTowerCrown) {
            crownVer = "3.2.0";
        }
        DrawRoundedPanel({152.0f, 146.0f, 752.0f, 58.0f}, 0x261A0FE8u, 12.0f, -324.0f);
        if (hasTowerCrown && sprites_) {
            DrawSpr("spr_player_crown_icon", 0, 194.0f, 175.0f, 1.45f, 1.45f, 0.0f,
                    ColorRGBA::White(), -327.0f);
        }
        if (text_) {
            const std::string crownText = hasTowerCrown
                ? ("你在v" + crownVer + "通关了全部魔塔关卡。")
                : std::string("冒险战绩：你还没有完成全部魔塔关卡。");
            DrawTxtAligned(crownText, hasTowerCrown ? 236.0f : 172.0f, 175.0f, 17.5,
                           hasTowerCrown ? 0xFFFFE382u : 0xFFE8E0D2u, 650.0,
                           TextStyleSpec::Button(false), 0.0f, 0.5f, -328.0f);
        }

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
            const bool unlocked = progression_->IsAttireUnlocked(*saveData_, ad.id);
            bool equipped = unlocked && (ad.IsPlayerAttire() && curPlayerAttire == ad.id);
            if (unlocked && !ad.IsPlayerAttire()) {
                if (const OwnedCardSave* oc = progression_->FindOwnedCard(*saveData_, ad.targetCard)) {
                    equipped = (oc->attireId == ad.numericId);
                }
            }
            DrawRoundedPanel(cell, equipped ? 0x4A3318ECu : (hov ? 0x352516E0u : 0x23180FD4u), 12.0f, -324.0f);
            if (sprites_ && !ad.icon.empty()) {
                const ColorRGBA tint = unlocked ? ColorRGBA::White() : ColorRGBA{0.45f, 0.45f, 0.48f, 0.85f};
                DrawSpr(ad.icon, 0, cell.x + 40.0f, cell.CenterY(), 0.58f, 0.58f, 0.0f,
                                     tint, -327.0f);
            }
            if (text_) {
                DrawTxtStyled(ad.name, cell.x + 78.0f, cell.y + 12.0f, 16.5,
                                      !unlocked ? 0xFF9C9488u : (equipped ? 0xFFFFE27Au : 0xFFFFF6E6u),
                                      156.0, TextStyleSpec::Button(false), -328.0f);
                const char* subLabel = !unlocked ? "[未解锁]"
                                     : (equipped ? "[已穿戴]" : (ad.IsPlayerAttire() ? "角色时装" : "卡片皮肤"));
                DrawTxtStyled(subLabel, cell.x + 78.0f, cell.y + 46.0f, 14.5,
                                      !unlocked ? 0xFF8C8276u : (equipped ? 0xFF9EFF82u : 0xFFCFC4B4u),
                                      156.0, TextStyleSpec::Body(false), -328.0f);
            }
        }
    }

    // ---- Right Panel Content ----
    if (pkgRightTab_ == 0) {
        const auto& allCards = catalog_->GetCards();
        const int totalRows = std::max(7, (static_cast<int>(allCards.size()) + 7) / 8);
        std::string lockedHoverId;
        std::string ownedHoverId;
        for (int r = 0; r < totalRows; ++r) {
            const float cy = 192.0f + static_cast<float>(r) * 94.0f - scrollY_;
            if (cy < 142.0f || cy > 786.0f) continue;
            for (int c = 0; c < 8; ++c) {
                const float cx = 1036.0f + static_cast<float>(c) * 89.0f;
                if (sprites_) {
                    DrawSpr("spr_package_slot_bg", 0, cx, cy, 0.88f, 0.88f, 0.0f,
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
                        DrawCard(cd.id, oc->shape, oc->star, cx, cy, 0.245f, -328.0f, false, sel, hov);
                        if (hov) ownedHoverId = cd.id;
                    } else {
                        DrawCard(cd.id, 0, 0, cx, cy, 0.245f, -328.0f, true, false, false);
                        if (hov) lockedHoverId = cd.id;
                    }
                }
            }
        }
        if ((!lockedHoverId.empty() || !ownedHoverId.empty()) && text_ &&
            !cardEditMenuOpen_ && !gemEditMenuOpen_ && !cardAttireMenuOpen_) {
            const std::string tip = !lockedHoverId.empty()
                ? ("解锁方式：" + progression_->GetCardUnlockLocation(lockedHoverId))
                : std::string("左键点击调节卡片\n右键点击查看情报");
            float tw = 0.0f, th = 0.0f;
            text_->MeasureText(tip, 19.0, 520.0, TextStyleSpec::Body(false), tw, th);
            const float boxW = tw + 30.0f;
            const float boxH = std::max(46.0f, th + 22.0f);
            const float bx = std::clamp(input.mouseX + 18.0f, 12.0f, kLogicalWidth - boxW - 12.0f);
            const float by = std::clamp(input.mouseY + 18.0f, 12.0f, kLogicalHeight - boxH - 12.0f);
            DrawRoundedPanel({bx, by, boxW, boxH}, 0x2A1B10F2u, 10.0f, -345.0f);
            DrawTxtStyled(tip, bx + 15.0f, by + 11.0f, 19.0, 0xFFFFF6E6u, 520.0,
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
            const bool unlocked = isWeapon
                ? progression_->IsWeaponUnlocked(*saveData_, id)
                : progression_->IsGemUnlocked(*saveData_, id);
            bool gemEquipped = false;
            if (!isWeapon && unlocked) {
                for (int j = 0; j < 3; ++j) {
                    if (progression_->GetEquippedWeaponGemAtSlot(*saveData_, slot, j) == id) {
                        gemEquipped = true;
                        break;
                    }
                }
            }
            const bool equipped = unlocked && (isWeapon
                ? (progression_->GetEquippedWeaponInSlot(*saveData_, slot) == id)
                : gemEquipped);
            const bool hov = cell.Contains(input.mouseX, input.mouseY);

            DrawRoundedPanel(cell, equipped ? 0x4A3418EEu : (hov ? 0x352516E2u : 0x24180FDAu), 12.0f, -325.0f);
            if (sprites_ && !icon.empty()) {
                const ColorRGBA tint = unlocked ? ColorRGBA::White() : ColorRGBA{0.45f, 0.45f, 0.48f, 0.85f};
                DrawSpr(icon, 0, cell.x + 42.0f, cell.CenterY(), 0.78f, 0.78f, 0.0f,
                                     tint, -328.0f);
            }
            if (text_) {
                std::string titleText = name;
                if (!isWeapon && unlocked) {
                    titleText += " Lv." + std::to_string(progression_->GetGemLevel(*saveData_, id));
                }
                const double maxW = (!isWeapon && unlocked) ? 194.0 : 260.0;
                DrawTxtStyled(titleText, cell.x + 84.0f, cell.y + 12.0f, 18.0,
                                      !unlocked ? 0xFF9C9488u : (equipped ? 0xFFFFE27Au : 0xFFFFF8ECu),
                                      maxW, TextStyleSpec::Button(false), -329.0f);
                const std::string sub = !unlocked
                    ? (std::string(WeaponSlotLabel(slot)) + " · [未解锁]")
                    : (equipped
                           ? (isWeapon ? "已装配（点击卸下）" : "已镶嵌 · 右键编辑星级")
                           : (std::string(WeaponSlotLabel(slot)) + (isWeapon ? " · 点击装备" : " · 左键镶嵌/右键编辑")));
                DrawTxtStyled(sub, cell.x + 84.0f, cell.y + 44.0f, 15.5,
                                      !unlocked ? 0xFF8C8276u : (equipped ? 0xFF9EFF82u : 0xFFCFC4B4u),
                                      maxW, TextStyleSpec::Body(false), -329.0f);
            }
            if (!isWeapon && unlocked) {
                const Rect editPill{cell.x + 282.0f, cell.y + 21.0f, 62.0f, 36.0f};
                const bool editHov = editPill.Contains(input.mouseX, input.mouseY);
                DrawCommonButton(editPill.CenterX(), editPill.CenterY(), 0.39f, "编辑",
                                 editHov, false, -329.0f, 14.5);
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
                DrawSpr("spr_package_slot_bg", 1, cell.x + 48.0f, cell.CenterY(), 0.78f, 0.78f, 0.0f,
                                     ColorRGBA::White(), -326.0f);
                DrawSpr("spr_craft_material", m.iconIndex, cell.x + 48.0f, cell.CenterY(), 0.78f, 0.78f, 0.0f,
                                     ColorRGBA::White(), -328.0f);
            }
            if (text_) {
                DrawTxtStyled(m.name, cell.x + 92.0f, cell.y + 18.0f, 18.5, 0xFFFFE58Au, 134.0,
                                      TextStyleSpec::Button(false), -329.0f);
                char cntBuf[48];
                std::snprintf(cntBuf, sizeof(cntBuf), "持有：%d", cnt);
                DrawTxtStyled(cntBuf, cell.x + 92.0f, cell.y + 56.0f, 18.0, 0xFFFFFFFFu, 134.0,
                                      TextStyleSpec::HudDigit(false), -329.0f);
            }
        }
    }

    // Gold footer & Close button
    EndTabContentAnim();
    if (text_) {
        char goldStr[64];
        std::snprintf(goldStr, sizeof(goldStr), "%d", saveData_->gold);
        DrawTxtAligned(goldStr, 1200.0f, 933.5f, 21.0, 0xFFFFE055u, 200.0,
                               TextStyleSpec::HudDigit(false), 1.0f, 0.5f, -329.0f);
    }
    DrawCloseButton(1760.0f, 943.0f, -335.0f, input);

    // Original obj_card_edit_menu / obj_gem_edit_menu / obj_card_attire_menu submenus.
    if (cardEditMenuOpen_) {
        DrawRoundedPanel({0.0f, 0.0f, kLogicalWidth, kLogicalHeight}, 0x00000080u, 0.0f, -400.0f);
        if (sprites_) {
            DrawSpr("spr_pause_menu", 0, 960.0f, 540.0f, 1.8f, 1.8f, 0.0f,
                                 ColorRGBA::White(), -410.0f);
        }
        if (drawCardFn_) {
            DrawCard(selectedCardId_, cardEditShape_, cardEditStar_, 726.0f, 474.0f, 0.27f, -418.0f, false, true, true);
        }
        if (text_) {
            DrawTxtStyled("卡片信息编辑", 960.0f, 372.0f, 29.0, 0xFFFFF6E6u,
                                  420.0, TextStyleSpec::Title(true), -415.0f, true, true);
            const CardDef* cd = catalog_->FindCard(selectedCardId_);
            const std::string nm = (cd && !cd->GetShape(cardEditShape_).name.empty())
                ? cd->GetShape(cardEditShape_).name : selectedCardId_;
            DrawTxtStyled(nm, 726.0f, 540.0f, 17.5, 0xFFFFE484u,
                                  136.0, TextStyleSpec::Button(true), -418.0f, true, true);
        }
        DrawCommonButton(726.0f, 586.0f, 0.62f, "卡片时装",
                         Rect{674.0f, 566.0f, 104.0f, 40.0f}.Contains(input.mouseX, input.mouseY),
                         false, -420.0f, 16.0);
        DrawCommonButton(726.0f, 634.0f, 0.62f, "前往强化",
                         Rect{674.0f, 614.0f, 104.0f, 40.0f}.Contains(input.mouseX, input.mouseY),
                         false, -420.0f, 16.0);

        const char* rowLabels[3] = {"星级", "转职", "技能"};
        const int rowVals[3] = {cardEditStar_, cardEditShape_, cardEditSkill_};
        const int rowCaps[3] = {cardEditMaxStar_, cardEditMaxShape_, cardEditMaxSkill_};
        const float rowYs[3] = {452.0f, 524.0f, 596.0f};
        for (int row = 0; row < 3; ++row) {
            if (text_) {
                DrawTxtAligned(rowLabels[row], 812.0f, rowYs[row], 20.5, 0xFFFFF5E2u,
                                       60.0, TextStyleSpec::Button(false), 0.0f, 0.5f, -416.0f);
            }
            DrawRoundedPanel({980.0f, rowYs[row] - 19.0f, 116.0f, 38.0f}, 0x1D130BE6u, 10.0f, -415.0f);
            if (text_) {
                char valBuf[32];
                std::snprintf(valBuf, sizeof(valBuf), "%d / %d", rowVals[row], rowCaps[row]);
                DrawTxtStyled(valBuf, 1038.0f, rowYs[row], 18.5, 0xFFFFF5E2u,
                                      108.0, TextStyleSpec::HudDigit(true), -418.0f, true, true);
            }
            DrawPackageStepButtons(rowYs[row], input, -420.0f);
        }

        DrawCommonButton(810.0f, 696.0f, 0.76f, "确定",
                         Rect{744.0f, 668.0f, 132.0f, 56.0f}.Contains(input.mouseX, input.mouseY),
                         false, -420.0f, 18.5);
        DrawCommonButton(960.0f, 696.0f, 0.76f, "应用全部",
                         Rect{894.0f, 668.0f, 132.0f, 56.0f}.Contains(input.mouseX, input.mouseY),
                         false, -420.0f, 17.5);
        DrawCommonButton(1110.0f, 696.0f, 0.76f, "取消",
                         Rect{1044.0f, 668.0f, 132.0f, 56.0f}.Contains(input.mouseX, input.mouseY),
                         false, -420.0f, 18.5);
        DrawCloseButton(1245.0f, 352.0f, -421.0f, input);
    } else if (gemEditMenuOpen_) {
        DrawRoundedPanel({0.0f, 0.0f, kLogicalWidth, kLogicalHeight}, 0x00000080u, 0.0f, -400.0f);
        if (sprites_) {
            DrawSpr("spr_pause_menu", 0, 960.0f, 540.0f, 1.8f, 1.8f, 0.0f,
                                 ColorRGBA::White(), -410.0f);
        }
        const GemDef* gd = progression_->FindGem(selectedGemId_);
        if (sprites_) {
            DrawSpr("spr_package_gem_bg", 0, 726.0f, 476.0f, 1.05f, 1.05f, 0.0f,
                                 ColorRGBA::White(), -416.0f);
            if (gd && !gd->icon.empty()) {
                DrawSpr(gd->icon, 0, 726.0f, 476.0f, 1.02f, 1.02f, 0.0f,
                                     ColorRGBA::White(), -418.0f);
            }
        }
        if (text_) {
            DrawTxtStyled("宝石信息编辑", 960.0f, 372.0f, 29.0, 0xFFFFF6E6u,
                                  420.0, TextStyleSpec::Title(true), -415.0f, true, true);
            DrawTxtStyled(gd ? gd->name : selectedGemId_, 726.0f, 548.0f, 17.5, 0xFFFFE484u,
                                  136.0, TextStyleSpec::Button(true), -418.0f, true, true);
            if (gd) {
                DrawTxtStyled(WeaponSlotLabel(gd->slot), 726.0f, 574.0f, 14.5, 0xFFD8CFC2u,
                                      136.0, TextStyleSpec::Body(true), -418.0f, true, true);
            }
            DrawTxtAligned("星级", 812.0f, 456.0f, 20.5, 0xFFFFF5E2u,
                                   60.0, TextStyleSpec::Button(false), 0.0f, 0.5f, -416.0f);
        }
        DrawCommonButton(726.0f, 622.0f, 0.62f, "前往强化",
                         Rect{674.0f, 602.0f, 104.0f, 40.0f}.Contains(input.mouseX, input.mouseY),
                         false, -420.0f, 16.0);
        DrawRoundedPanel({980.0f, 437.0f, 116.0f, 38.0f}, 0x1D130BE6u, 10.0f, -415.0f);
        if (text_) {
            char valBuf[32];
            std::snprintf(valBuf, sizeof(valBuf), "%d / %d", gemEditLevel_, gemEditMaxLevel_);
            DrawTxtStyled(valBuf, 1038.0f, 456.0f, 18.5, 0xFFFFF5E2u,
                                  108.0, TextStyleSpec::HudDigit(true), -418.0f, true, true);
        }
        DrawPackageStepButtons(456.0f, input, -420.0f);

        DrawRoundedPanel({812.0f, 496.0f, 420.0f, 150.0f}, 0x22160CE8u, 12.0f, -415.0f);
        if (text_ && gd) {
            const auto lines = progression_->GetGemStatLines(*saveData_, gd->id, gemEditLevel_);
            if (lines.empty()) {
                DrawTxtStyled(gd->description, 828.0f, 514.0f, 16.5, 0xFFF5EFE3u,
                                      388.0, TextStyleSpec::Body(false), -418.0f);
            } else {
                for (size_t k = 0; k < lines.size() && k < 4; ++k) {
                    DrawTxtStyled(lines[k], 828.0f, 510.0f + static_cast<float>(k) * 32.0f,
                                          16.5, 0xFFF5EFE3u, 388.0, TextStyleSpec::Body(false), -418.0f);
                }
            }
        }

        DrawCommonButton(810.0f, 696.0f, 0.76f, "确定",
                         Rect{744.0f, 668.0f, 132.0f, 56.0f}.Contains(input.mouseX, input.mouseY),
                         false, -420.0f, 18.5);
        DrawCommonButton(960.0f, 696.0f, 0.76f, "应用全部",
                         Rect{894.0f, 668.0f, 132.0f, 56.0f}.Contains(input.mouseX, input.mouseY),
                         false, -420.0f, 17.5);
        DrawCommonButton(1110.0f, 696.0f, 0.76f, "取消",
                         Rect{1044.0f, 668.0f, 132.0f, 56.0f}.Contains(input.mouseX, input.mouseY),
                         false, -420.0f, 18.5);
        DrawCloseButton(1245.0f, 352.0f, -421.0f, input);
    } else if (cardAttireMenuOpen_) {
        DrawRoundedPanel({0.0f, 0.0f, kLogicalWidth, kLogicalHeight}, 0x00000080u, 0.0f, -400.0f);
        if (sprites_) {
            DrawSpr("spr_card_attire_menu", 0, 960.0f, 540.0f, 1.8f, 1.8f, 0.0f,
                                 ColorRGBA::White(), -410.0f);
            DrawSpr("spr_tower_cake_page_btn", 0, 820.0f, 540.0f, 0.9f, 0.9f, 0.0f,
                                 ColorRGBA::White(), -420.0f);
            DrawSpr("spr_tower_cake_page_btn", 1, 1100.0f, 540.0f, -0.9f, 0.9f, 0.0f,
                                 ColorRGBA::White(), -420.0f);
        }
        if (text_) {
            DrawTxtStyled("卡片时装选择", 960.0f, 380.0f, 30.0, 0xFFFFF6E6u,
                                  420.0, TextStyleSpec::Title(true), -415.0f, true, true);
        }
        auto candidates = CardAttireCandidates();
        if (candidates.empty()) candidates.push_back("");
        const int nCand = std::max(1, static_cast<int>(candidates.size()));
        const int curIdx = ((cardAttireIdx_ % nCand) + nCand) % nCand;
        constexpr float kCardClipL = 852.0f;
        constexpr float kCardClipR = 1068.0f;
        constexpr float kCardWinW = kCardClipR - kCardClipL; // 216px strictly inside arrows @(820, 1100)
        auto drawCardAttireEntry = [&](int entryIdx, float dx, bool clipToWin) {
            const int safeIdx = ((entryIdx % nCand) + nCand) % nCand;
            const std::string& aid = candidates[static_cast<size_t>(safeIdx)];
            const AttireDef* a = progression_->FindAttire(aid);
            std::string slotSpr = "spr_slot_blue";
            if (const CardDef* cdef = catalog_->FindCard(selectedCardId_)) {
                if (!cdef->cardSlotSprite.empty()) slotSpr = cdef->cardSlotSprite;
            }
            if (a && sprites_ && !a->icon.empty()) {
                if (clipToWin) {
                    DrawSprClippedH(slotSpr, 0, 960.0f + dx, 520.0f, 0.32f, 0.32f,
                                    ColorRGBA::White(), -417.0f, kCardClipL, kCardClipR);
                    DrawSprClippedH(a->icon, 0, 960.0f + dx, 536.0f, 1.0f, 1.0f,
                                    ColorRGBA::White(), -418.0f, kCardClipL, kCardClipR);
                } else {
                    DrawSpr(slotSpr, 0, 960.0f + dx, 520.0f, 0.32f, 0.32f, 0.0f, ColorRGBA::White(), -417.0f);
                    DrawSpr(a->icon, 0, 960.0f + dx, 536.0f, 1.0f, 1.0f, 0.0f, ColorRGBA::White(), -418.0f);
                }
            } else if (clipToWin && sprites_) {
                const OwnedCardSave* oc = progression_->FindOwnedCard(*saveData_, selectedCardId_);
                const int sh = oc ? oc->shape : 0;
                const std::string baseSpr = cardSpriteFn_ ? cardSpriteFn_(selectedCardId_, sh)
                                                          : ("spr_" + selectedCardId_);
                DrawSprClippedH(slotSpr, 0, 960.0f + dx, 520.0f, 0.25f, 0.25f,
                                ColorRGBA::White(), -417.0f, kCardClipL, kCardClipR);
                DrawSprClippedH(baseSpr, 0, 960.0f + dx, 534.0f, 0.72f, 0.72f,
                                ColorRGBA::White(), -418.0f, kCardClipL, kCardClipR);
            } else if (drawCardFn_) {
                const OwnedCardSave* oc = progression_->FindOwnedCard(*saveData_, selectedCardId_);
                DrawCard(selectedCardId_, oc ? oc->shape : 0, oc ? oc->star : 0,
                         960.0f + dx, 520.0f, 0.25f, -418.0f, false, false, false);
            }
            if (text_) {
                const float absDx = std::fabs(dx);
                if (!clipToWin || absDx < 74.0f) {
                    const float fade = clipToWin ? std::clamp(1.0f - absDx / 74.0f, 0.0f, 1.0f) : 1.0f;
                    const float prevA = animAlpha_;
                    animAlpha_ *= fade;
                    DrawTxtStyled(a ? a->name : "无", 960.0f + dx, 608.0f, 21.0, 0xFFFFF5E2u,
                                  160.0, TextStyleSpec::Button(true), -418.0f, true, true);
                    animAlpha_ = prevA;
                }
            }
        };
        if (cardAttireAnimTick_ >= 0 && GetUiAnimLevel() >= 2 && nCand > 1 &&
            ((cardAttireFromIdx_ % nCand) + nCand) % nCand != curIdx) {
            const float p = static_cast<float>(cardAttireAnimTick_) / static_cast<float>(kAttireSlideFrames);
            const float e = EaseOutCubicPanel(p);
            const float shift = kCardWinW * e;
            drawCardAttireEntry(cardAttireFromIdx_, -static_cast<float>(cardAttireAnimDir_) * shift, true);
            drawCardAttireEntry(curIdx, static_cast<float>(cardAttireAnimDir_) * (kCardWinW - shift), true);
        } else {
            drawCardAttireEntry(curIdx, 0.0f, false);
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
        RequestClose();
        return;
    }

    // Toggle between Town Shop and Camp Shop
    if (Rect{1430.0f, 150.0f, 210.0f, 52.0f}.Contains(input.mouseX, input.mouseY)) {
        TriggerTabSwitchAnim(campMode ? 1 : 0, campMode ? 0 : 1);
        activePanel_ = campMode ? TownPanelKind::Shop : TownPanelKind::CampShop;
        shopPage_ = 1;
        PlayClick();
        return;
    }

    if (!campMode) {
        for (int i = 0; i < 5; ++i) {
            const float tx = 217.0f + static_cast<float>(i) * 183.0f;
            if (Rect{tx - 88.0f, 148.0f, 176.0f, 58.0f}.Contains(input.mouseX, input.mouseY)) {
                TriggerTabSwitchAnim(shopTab_, i);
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

    // Buy clicks on goods cells (upstream obj_shop_buy_btn / obj_camp_shop_buy_btn:
    // validate prerequisites & balance BEFORE opening purchase confirmation dialog!)
    const bool sandboxFree = progression_->IsShowcaseUnlocked(*saveData_, *catalog_);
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
                    return;
                }
                if (campMode) {
                    const OwnedCardSave* oc = progression_->FindOwnedCard(*saveData_, g->unlockItemId);
                    if (!oc && !sandboxFree) {
                        PlayClick(0.65f);
                        if (toastFn_) toastFn_("该卡片未解锁，无法购买");
                        return;
                    }
                    if (g->targetShape >= 2 && !sandboxFree) {
                        const int curMaxShape = oc ? std::max(oc->shape, oc->maxShape) : 0;
                        if (curMaxShape < g->targetShape - 1) {
                            PlayClick(0.65f);
                            if (toastFn_) toastFn_("请先购买一转");
                            return;
                        }
                    }
                    const int haveCoin = (g->coinType == "camp_coin")
                        ? progression_->GetMaterialCount(*saveData_, "camp_coin")
                        : (progression_->GetMaterialCount(*saveData_, "less_camp_coin") + saveData_->campCurrency);
                    if (!sandboxFree && haveCoin < g->cost) {
                        PlayClick(0.65f);
                        if (toastFn_) toastFn_("营地货币不足");
                        return;
                    }
                } else {
                    const std::string& itemKey = !g->unlockItemId.empty() ? g->unlockItemId : g->id;
                    const int maxSlots = progression_->GetMaxDeckSlots(*saveData_);
                    if (itemKey == "card_slot_19" && maxSlots < 18) {
                        PlayClick(0.65f);
                        if (toastFn_) toastFn_("请先购买前18个卡槽");
                        return;
                    }
                    if (itemKey == "card_slot_20" && maxSlots < 19) {
                        PlayClick(0.65f);
                        if (toastFn_) toastFn_("请先购买第19个卡槽");
                        return;
                    }
                    if (itemKey == "card_slot_21" && maxSlots < 20) {
                        PlayClick(0.65f);
                        if (toastFn_) toastFn_("请先购买第20个卡槽");
                        return;
                    }
                    if (!sandboxFree && saveData_->gold < g->cost) {
                        PlayClick(0.65f);
                        if (toastFn_) toastFn_("金币不足");
                        return;
                    }
                }
                shopConfirmOpen_ = true;
                shopConfirmCamp_ = campMode;
                shopConfirmGoodId_ = g->id;
                PlayClick();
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
            DrawSpr("spr_shop_bg", 0, 960.0f, 540.0f, 0.9f, 0.9f, 0.0f, ColorRGBA::White(), -320.0f);
            DrawSpr("spr_shop_bg_2", 0, 960.0f, 598.0f, 1.8f, 1.8f, 0.0f, ColorRGBA::White(), -322.0f);
            const char* tabSprs[5] = {
                "spr_shop_select_btn_1", "spr_shop_select_btn_2", "spr_shop_select_btn_3",
                "spr_shop_select_btn_4", "spr_shop_select_btn_5"
            };
            for (int i = 0; i < 5; ++i) {
                DrawSpr(tabSprs[i], shopTab_ == i ? 1 : 0,
                                     217.0f + static_cast<float>(i) * 183.0f, 177.0f,
                                     1.8f, 1.8f, 0.0f, ColorRGBA::White(), -325.0f);
            }
            DrawSpr("spr_shop_page_btn", 0, 1245.0f, 975.0f, 1.8f, 1.8f, 0.0f, ColorRGBA::White(), -325.0f);
            DrawSpr("spr_shop_page_btn", 1, 1445.0f, 975.0f, -1.8f, 1.8f, 0.0f, ColorRGBA::White(), -325.0f);
        }
        if (text_) {
            char goldBuf[64], pageBuf[32];
            std::snprintf(goldBuf, sizeof(goldBuf), "%d", saveData_->gold);
            std::snprintf(pageBuf, sizeof(pageBuf), "%d / %d", shopPage_, maxPage);
            DrawTxtAligned(goldBuf, 476.0f, 976.0f, 21.0, 0xFFFFE055u, 180.0,
                                   TextStyleSpec::HudDigit(false), 1.0f, 0.5f, -328.0f);
            DrawTxtStyled(pageBuf, 1345.0f, 975.0f, 22.0, 0xFFFFFFFFu, 140.0,
                                  TextStyleSpec::HudDigit(true), -328.0f, true, true);
        }
    } else {
        if (sprites_) {
            DrawSpr("spr_camp_shop_bg", 0, 960.0f, 540.0f, 0.88f, 0.88f, 0.0f, ColorRGBA::White(), -320.0f);
            DrawSpr("spr_camp_shop_coin_display", 0, 1180.0f, 248.0f, 1.8f, 1.8f, 0.0f, ColorRGBA::White(), -325.0f);
            DrawSpr("spr_camp_shop_coin_display", 0, 1510.0f, 248.0f, 1.8f, 1.8f, 0.0f, ColorRGBA::White(), -325.0f);
            DrawSpr("spr_craft_material", 13, 1070.0f, 248.0f, 0.75f, 0.75f, 0.0f, ColorRGBA::White(), -326.0f);
            DrawSpr("spr_craft_material", 14, 1400.0f, 248.0f, 0.75f, 0.75f, 0.0f, ColorRGBA::White(), -326.0f);
            DrawSpr("spr_camp_shop_prev_btn", 0, 830.0f, 968.0f, 1.6f, 1.6f, 0.0f, ColorRGBA::White(), -325.0f);
            DrawSpr("spr_camp_shop_page_bg", 0, 960.0f, 968.0f, 1.8f, 1.8f, 0.0f, ColorRGBA::White(), -325.0f);
            DrawSpr("spr_camp_shop_next_btn", 0, 1090.0f, 968.0f, 1.6f, 1.6f, 0.0f, ColorRGBA::White(), -325.0f);
        }
        if (text_) {
            const int lessCoin = progression_->GetMaterialCount(*saveData_, "less_camp_coin") + saveData_->campCurrency;
            const int campCoin = progression_->GetMaterialCount(*saveData_, "camp_coin");
            char c1[32], c2[32], pg[32];
            std::snprintf(c1, sizeof(c1), "%d", lessCoin);
            std::snprintf(c2, sizeof(c2), "%d", campCoin);
            std::snprintf(pg, sizeof(pg), "%d / %d", shopPage_, maxPage);
            DrawTxtStyled(c1, 1200.0f, 248.0f, 22.0, 0xFFFFFFFFu, 180.0, TextStyleSpec::HudDigit(true), -328.0f, true, true);
            DrawTxtStyled(c2, 1530.0f, 248.0f, 22.0, 0xFFFFE266u, 180.0, TextStyleSpec::HudDigit(true), -328.0f, true, true);
            DrawTxtStyled(pg, 960.0f, 968.0f, 21.0, 0xFF2B1A0Au, 130.0, TextStyleSpec::InkOnLight(true), -328.0f, true, true);
        }
    }

    // Switch Shop <-> CampShop button (original spr_shop_change_btn_1 / _2)
    const Rect swBtn{1430.0f, 150.0f, 210.0f, 52.0f};
    const bool swHov = swBtn.Contains(input.mouseX, input.mouseY);
    if (sprites_) {
        DrawSpr(campMode ? "spr_shop_change_btn_2" : "spr_shop_change_btn_1",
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
                DrawSpr(campMode ? "spr_camp_shop_goods_bg" : "spr_shop_goods_bg",
                                     0, cx, cy, 1.8f, 1.8f, 0.0f, ColorRGBA::White(), -324.0f);
            }
            const int idx = (shopPage_ - 1) * perPage + r * 4 + c;
            if (idx >= static_cast<int>(goods.size())) continue;
            const ShopGoodDef* g = goods[static_cast<size_t>(idx)];
            const bool soldOut = progression_->IsShopItemSoldOut(*saveData_, g->id);
            const bool hov = Rect{cx - 190.0f, cy - 76.0f, 380.0f, 152.0f}.Contains(input.mouseX, input.mouseY);

            // Render item icon on left of card (0 stars in Town Shop; owned star in Camp Shop)
            const float iconX = cx - (campMode ? 105.0f : 122.0f);
            if ((g->type == "card" || g->type == "camp") && drawCardFn_ && catalog_->FindCard(g->unlockItemId)) {
                int previewStar = 0;
                if (campMode) {
                    if (const OwnedCardSave* oc = progression_->FindOwnedCard(*saveData_, g->unlockItemId)) {
                        previewStar = std::clamp(oc->star, 0, ProgressionSystem::kMaxCardStarLevel);
                    }
                }
                DrawCard(g->unlockItemId, std::max(0, g->targetShape), previewStar, iconX, cy, 0.28f, -327.0f, soldOut, false, hov);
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
                    DrawSpr(iconSpr, iconFrame, iconX, cy, 0.92f, 0.92f, 0.0f, ColorRGBA::White(), -327.0f);
                }
            }

            // Name, price & buy button
            if (text_) {
                char priceBuf[64];
                if (campMode) {
                    std::snprintf(priceBuf, sizeof(priceBuf), "%s %d",
                                  g->coinType == "camp_coin" ? "营地金币" : "补给币", g->cost);
                    DrawTxtStyled(g->displayName, cx - 36.0f, cy - 56.0f, 19.5,
                                          0xFF3E2610u, 215.0, TextStyleSpec::CleanInk(false, 700), -328.0f);
                    DrawTxtStyled(priceBuf, cx - 36.0f, cy - 16.0f, 18.0,
                                          0xFF8A4B0Eu, 215.0, TextStyleSpec::CleanInk(false, 700), -328.0f);
                } else {
                    std::snprintf(priceBuf, sizeof(priceBuf), "金币 %d", g->cost);
                    DrawTxtAligned(g->displayName, cx + 77.0f, cy - 47.5f, 18.5,
                                           0xFF3E2610u, 212.0, TextStyleSpec::CleanInk(true, 700),
                                           0.5f, 0.5f, -328.0f);
                    DrawTxtAligned(priceBuf, cx + 77.0f, cy + 1.0f, 18.0,
                                           0xFFFFE066u, 212.0, TextStyleSpec::Body(false),
                                           0.5f, 0.5f, -328.0f);
                }
            }

            if (soldOut) {
                if (campMode && sprites_) {
                    DrawSpr("spr_camp_shop_sold_out", 0, cx + 45.0f, cy + 20.0f, 1.15f, 1.15f, 0.0f,
                                         ColorRGBA::White(), -329.0f);
                } else if (sprites_) {
                    DrawSpr("spr_sold_out", 0, cx, cy, 1.8f, 1.8f, 0.0f,
                                         ColorRGBA::White(), -329.0f);
                } else if (text_) {
                    DrawTxtStyled("已拥有", cx, cy, 20.0, 0xFFD8CFC2u,
                                          140.0, TextStyleSpec::Button(true), -329.0f, true, true);
                }
            } else {
                const float bx = cx + (campMode ? 55.0f : 77.0f);
                const float by = cy + (campMode ? 44.0f : 48.0f);
                if (sprites_) {
                    DrawSpr(campMode ? "spr_camp_shop_buy_btn" : "spr_shop_buy_btn",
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
                DrawSpr("spr_camp_shop_buy_confirm_menu", 0, 960.0f, 540.0f, 1.8f, 1.8f,
                                     0.0f, ColorRGBA::White(), -410.0f);
            }
            if (text_ && g) {
                DrawTxtStyled("确定购买" + g->displayName + "吗？", 960.0f, 450.0f, 26.0,
                                      0xFF1A0E04u, 600.0, TextStyleSpec::CleanInk(true, 800), -415.0f, true, true);
                DrawTxtStyled("消耗货币", 720.0f, 530.0f, 22.0, 0xFF2B1A0Au, 160.0,
                                      TextStyleSpec::CleanInk(false, 700), -415.0f);
            }
            const int coinIcon = (g && g->coinType == "camp_coin") ? 14 : 13;
            if (sprites_) {
                DrawSpr("spr_craft_material", coinIcon, 890.0f, 530.0f, 0.9f, 0.9f,
                                     0.0f, ColorRGBA::White(), -415.0f);
                DrawSpr("spr_camp_shop_coin_display", 0, 1040.0f, 530.0f, 1.8f, 1.8f,
                                     0.0f, ColorRGBA::White(), -415.0f);
            }
            if (text_ && g) {
                DrawTxtStyled(std::to_string(g->cost), 990.0f, 530.0f, 24.0, 0xFFFFE266u, 130.0,
                                      TextStyleSpec::HudDigit(true), -417.0f, true, true);
            }
            if (sprites_) {
                const bool okHov = Rect{838.0f, 613.0f, 244.0f, 94.0f}.Contains(input.mouseX, input.mouseY);
                const bool closeHov = Rect{1215.0f, 300.0f, 80.0f, 80.0f}.Contains(input.mouseX, input.mouseY);
                DrawSpr("spr_camp_shop_buy_confirm_btn", okHov ? 1 : 0,
                                     960.0f, 660.0f, 1.8f, 1.8f, 0.0f, ColorRGBA::White(), -420.0f);
                DrawSpr("spr_camp_shop_buy_confirm_close_btn", closeHov ? 1 : 0,
                                     1255.0f, 340.0f, 1.8f, 1.8f, 0.0f, ColorRGBA::White(), -420.0f);
            }
        } else {
            if (sprites_) {
                DrawSpr("spr_battle_escape_menu", 0, 960.0f, 540.0f, 1.5f, 1.5f,
                                     0.0f, ColorRGBA::White(), -410.0f);
            }
            if (text_ && g) {
                DrawTxtStyled("购买确认", 960.0f, 430.0f, 28.0, 0xFFFFF6E6u,
                                      400.0, TextStyleSpec::Title(true), -415.0f, true, true);
                DrawTxtStyled("确定购买" + g->displayName + "吗？", 960.0f, 518.0f, 23.0,
                                      0xFFFFF5E2u, 440.0, TextStyleSpec::Button(true), -415.0f, true, true);
                char priceLine[96];
                std::snprintf(priceLine, sizeof(priceLine), "价格：%d 金币", g->cost);
                DrawTxtStyled(priceLine, 960.0f, 554.0f, 20.0, 0xFFFFE066u, 360.0,
                                      TextStyleSpec::Body(true), -415.0f, true, true);
                if (g->type == "card_attire") {
                    DrawTxtStyled("你需要在背包中切换卡片时装。", 960.0f, 580.0f, 16.5,
                                          0xFFFFE066u, 440.0, TextStyleSpec::Body(true), -415.0f, true, true);
                } else if (g->type == "player_attire") {
                    DrawTxtStyled("在左上角的编辑菜单中切换角色时装。", 960.0f, 580.0f, 16.5,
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
        RequestClose();
        return;
    }

    // Mode tabs on left edge: Card Craft (299, 490) vs Gem Craft (299, 640)
    if (Rect{245.0f, 410.0f, 108.0f, 156.0f}.Contains(input.mouseX, input.mouseY)) {
        TriggerTabSwitchAnim(craftTab_, 0);
        craftTab_ = 0;
        craftFeedbackMsg_.clear();
        ResetScrollState();
        PlayClick();
        return;
    }
    if (Rect{245.0f, 568.0f, 108.0f, 156.0f}.Contains(input.mouseX, input.mouseY)) {
        TriggerTabSwitchAnim(craftTab_, 1);
        craftTab_ = 1;
        craftFeedbackMsg_.clear();
        ResetScrollState();
        PlayClick();
        return;
    }

    // Bottom 10 material slots: 3-to-1 material synthesis (upstream obj_craft_bg/Mouse_53.gml)
    const auto& mats = progression_->GetMaterials();
    for (int i = 0; i < 10 && i < static_cast<int>(mats.size()); ++i) {
        const float mx = 208.0f + static_cast<float>(i) * 84.0f;
        const float my = 994.0f;
        if (Rect{mx - 38.0f, my - 38.0f, 76.0f, 76.0f}.Contains(input.mouseX, input.mouseY)) {
            const auto& m = mats[static_cast<size_t>(i)];
            if (m.nextTierId.empty()) {
                PlayClick(0.60f);
                if (toastFn_) toastFn_(m.name + " 已是该系列最高阶材料");
            } else if (progression_->SynthesizeMaterial(*saveData_, m.id)) {
                NotifySaveChanged();
                PlayClick(0.92f);
                const MaterialDef* nextM = progression_->FindMaterial(m.nextTierId);
                const std::string msg = "合成成功：3 个 " + m.name + " → 1 个 " + (nextM ? nextM->name : m.nextTierId);
                craftFeedbackMsg_ = msg;
                craftFeedbackColor_ = 0xFF9EFF82u;
                if (toastFn_) toastFn_(msg);
            } else {
                PlayClick(0.60f);
                const std::string msg = m.name + " 数量不足 3 个，无法三合一进阶";
                craftFeedbackMsg_ = msg;
                craftFeedbackColor_ = 0xFFFFB56Au;
                if (toastFn_) toastFn_(msg);
            }
            return;
        }
    }

    if (craftTab_ == 0) {
        // 100% Deterministic Upstream Card Star Upgrade Confirm Button at (655, 758)
        if (Rect{520.0f, 720.0f, 270.0f, 76.0f}.Contains(input.mouseX, input.mouseY)) {
            const OwnedCardSave* oc = progression_->FindOwnedCard(*saveData_, selectedCardId_);
            if (!oc) {
                PlayClick(0.60f);
                craftFeedbackMsg_ = "请先在背包中解锁该卡片";
                craftFeedbackColor_ = 0xFFFF9A7Au;
                if (toastFn_) toastFn_(craftFeedbackMsg_);
                return;
            }
            if (selectedCardId_ == "magic_chicken") {
                PlayClick(0.60f);
                craftFeedbackMsg_ = "该卡片无法被强化";
                craftFeedbackColor_ = 0xFFFFB56Au;
                if (toastFn_) toastFn_(craftFeedbackMsg_);
                return;
            }
            const int curMaxStar = progression_->GetCardMaxStar(*saveData_, selectedCardId_);
            const int allowedMaxStar = progression_->GetMaxCardStarAllowed(*saveData_);
            if (curMaxStar >= ProgressionSystem::kMaxCardStarLevel) {
                PlayClick(0.60f);
                craftFeedbackMsg_ = "该卡片已达最高 16 星！";
                craftFeedbackColor_ = 0xFFFFE266u;
                if (toastFn_) toastFn_(craftFeedbackMsg_);
                return;
            }
            if (curMaxStar + 1 > allowedMaxStar) {
                PlayClick(0.60f);
                craftFeedbackMsg_ = "当前允许强化上限为 ★" + std::to_string(allowedMaxStar) +
                                    " 星，推进主线关卡可解锁更高星级上限！";
                craftFeedbackColor_ = 0xFFFFB56Au;
                if (toastFn_) toastFn_(craftFeedbackMsg_);
                return;
            }
            if (progression_->UpgradeCardStar(*saveData_, selectedCardId_, *catalog_, true)) {
                const int newMaxStar = progression_->GetCardMaxStar(*saveData_, selectedCardId_);
                RecordCardMaxStar(selectedCardId_, newMaxStar);
                NotifySaveChanged();
                PlayClick(0.95f);
                craftFeedbackMsg_ = "卡片已强化：★ " + std::to_string(curMaxStar) +
                                    " → ★ " + std::to_string(newMaxStar) + " 星！";
                craftFeedbackColor_ = 0xFF9EFF82u;
                if (toastFn_) toastFn_("卡片已强化");
            } else {
                PlayClick(0.60f);
                craftFeedbackMsg_ = "金币或强化材料不足，升级失败！";
                craftFeedbackColor_ = 0xFFFF8A6Au;
                if (toastFn_) toastFn_(craftFeedbackMsg_);
            }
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
                    craftFeedbackMsg_.clear();
                    PlayClick();
                    return;
                }
            }
        }
    } else {
        // 100% Deterministic Upstream Gem Upgrade Button at (655, 760)
        if (Rect{520.0f, 720.0f, 270.0f, 76.0f}.Contains(input.mouseX, input.mouseY)) {
            const GemDef* gdef = progression_->FindGem(selectedGemId_);
            if (!gdef || !progression_->IsGemUnlocked(*saveData_, selectedGemId_)) {
                PlayClick(0.60f);
                if (toastFn_) toastFn_("该宝石尚未解锁！");
                return;
            }
            const int curGemMax = progression_->GetGemMaxLevel(*saveData_, selectedGemId_);
            const int allowedGemMax = progression_->GetMaxGemLevelAllowed(*saveData_);
            if (curGemMax >= gdef->maxLevel) {
                PlayClick(0.60f);
                if (toastFn_) toastFn_("该宝石强化上限为 " + std::to_string(gdef->maxLevel) + " 星");
                return;
            }
            if (curGemMax + 1 > allowedGemMax) {
                PlayClick(0.60f);
                if (toastFn_) {
                    toastFn_("当前宝石允许强化上限为 Lv." + std::to_string(allowedGemMax) +
                             "，推进主线关卡可提升上限！");
                }
                return;
            }
            if (progression_->UpgradeGem(*saveData_, selectedGemId_, true)) {
                const int newLv = progression_->GetGemMaxLevel(*saveData_, selectedGemId_);
                RecordGemMaxLevel(selectedGemId_, newLv);
                NotifySaveChanged();
                PlayClick(0.95f);
                if (toastFn_) {
                    toastFn_("宝石已强化！当前星级：Lv." + std::to_string(newLv));
                }
            } else {
                PlayClick(0.60f);
                if (toastFn_) toastFn_("金币或强化水晶不足，升级失败！");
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
        DrawSpr("spr_craft_bg_base", 0, 960.0f, 540.0f, 0.9f, 0.9f, 0.0f, ColorRGBA::White(), -320.0f);
        DrawSpr("spr_craft_bg_left", 0, 960.0f, 540.0f, 0.9f, 0.9f, 0.0f, ColorRGBA::White(), -321.0f);
        DrawSpr("spr_craft_bg_right", 0, 960.0f, 540.0f, 0.9f, 0.9f, 0.0f, ColorRGBA::White(), -321.0f);
        DrawSpr("spr_craft_bg_bar", 0, 960.0f, 540.0f, 0.9f, 0.9f, 0.0f, ColorRGBA::White(), -321.0f);

        // Mode tabs (Card vs Gem)
        DrawSpr("spr_craft_select_btn", craftTab_ == 0 ? 1 : 0, 299.0f, 490.0f, 1.8f, 1.8f, 0.0f, ColorRGBA::White(), -325.0f);
        DrawSpr("spr_craft_card_text", craftTab_ == 0 ? 1 : 0, 299.0f, 490.0f, 1.6f, 1.6f, 0.0f, ColorRGBA::White(), -326.0f);
        DrawSpr("spr_craft_select_btn", craftTab_ == 1 ? 1 : 0, 299.0f, 640.0f, 1.8f, 1.8f, 0.0f, ColorRGBA::White(), -325.0f);
        DrawSpr("spr_craft_gem_text", craftTab_ == 1 ? 1 : 0, 299.0f, 640.0f, 1.6f, 1.6f, 0.0f, ColorRGBA::White(), -326.0f);

        DrawSpr("spr_craft_gold_require_bg", 0, 915.0f, 840.0f, 1.8f, 1.8f, 0.0f, ColorRGBA::White(), -324.0f);

        // Bottom 10 material slots (click 3 lower-tier materials to synthesize 1 higher-tier)
        const auto& mats = progression_->GetMaterials();
        for (int i = 0; i < 10; ++i) {
            const float mx = 208.0f + static_cast<float>(i) * 84.0f;
            const float my = 994.0f;
            DrawSpr("spr_package_slot_bg", 1, mx, my, 0.9f, 0.9f, 0.0f, ColorRGBA::White(), -324.0f);
            if (i < static_cast<int>(mats.size())) {
                const auto& m = mats[static_cast<size_t>(i)];
                DrawSpr("spr_craft_material", m.iconIndex, mx, my, 0.85f, 0.85f, 0.0f, ColorRGBA::White(), -326.0f);
                if (text_) {
                    char mb[24];
                    std::snprintf(mb, sizeof(mb), "%d", progression_->GetMaterialCount(*saveData_, m.id));
                    DrawTxtStyled(mb, mx + 22.0f, my + 28.0f, 16.5, 0xFFFFFFFFu, 72.0,
                                  TextStyleSpec::HudDigit(true), -328.0f, true, true);
                }
            }
        }
    }

    if (text_) {
        char gStr[64];
        std::snprintf(gStr, sizeof(gStr), "%d", saveData_->gold);
        DrawTxtAligned(gStr, 1718.0f, 1015.0f, 22.0, 0xFFFFE055u, 220.0,
                       TextStyleSpec::HudDigit(false), 1.0f, 0.5f, -328.0f);
    }

    BeginTabContentAnim();
    if (craftTab_ == 0) {
        // Left Card Deterministic Upgrade Altar (objects/obj_craft_bg/Draw_0.gml)
        const CardDef* cdef = catalog_->FindCard(selectedCardId_);
        const OwnedCardSave* oc = progression_->FindOwnedCard(*saveData_, selectedCardId_);
        const int curMaxStar = oc ? progression_->GetCardMaxStar(*saveData_, selectedCardId_) : 0;
        const int curShape = oc ? oc->shape : 0;
        const int allowedMaxStar = progression_->GetMaxCardStarAllowed(*saveData_);
        const bool cannotUpgradeCard = (selectedCardId_ == "magic_chicken");

        if (sprites_ && cdef) {
            DrawSpr("spr_craft_material_bg", 0, 505.0f, 330.0f, 1.8f, 1.8f, 0.0f, ColorRGBA::White(), -325.0f);
            DrawSpr("spr_craft_material_bg", 0, 805.0f, 330.0f, 1.8f, 1.8f, 0.0f, ColorRGBA::White(), -325.0f);
            DrawSpr("spr_craft_slot_bg", 0, 655.0f, 465.0f, 1.8f, 1.8f, 0.0f, ColorRGBA::White(), -325.0f);
            DrawSpr("spr_craft_slot_text", 1, 505.0f, 330.0f, 1.8f, 1.8f, 0.0f, ColorRGBA::White(), -329.0f);
            DrawSpr("spr_craft_slot_text", 2, 805.0f, 330.0f, 1.8f, 1.8f, 0.0f, ColorRGBA::White(), -329.0f);
            DrawSpr("spr_craft_slot_text", 0, 655.0f, 465.0f, 1.8f, 1.8f, 0.0f, ColorRGBA::White(), -329.0f);
        }
        if (cdef && drawCardFn_) {
            DrawCard(selectedCardId_, curShape, curMaxStar, 655.0f, 462.0f, 0.30f, -328.0f, false, true, true);
        }

        if (cdef) {
            const CardShapeStats& st = cdef->GetShape(curShape);
            const int nextStar = std::min(ProgressionSystem::kMaxCardStarLevel, curMaxStar + 1);
            const CardCraftRule* rule = (!cannotUpgradeCard && curMaxStar < ProgressionSystem::kMaxCardStarLevel)
                ? progression_->GetCardUpgradeRule(nextStar)
                : nullptr;
            const int goldNeed = rule ? rule->goldAmount : 0;

            int displaySpices = 0;
            bool useEnhancedSpices = false;
            int displayClovers = 0;
            bool useEnhancedClovers = false;
            std::string spiceName = "香料";
            std::string cloverName = "无需四叶草";

            if (rule) {
                if (const MaterialDef* md = progression_->FindMaterial(rule->spicesRequire)) {
                    spiceName = md->name;
                    if (sprites_) {
                        DrawSpr("spr_craft_material", md->iconIndex, 505.0f, 330.0f, 0.88f, 0.88f,
                                0.0f, ColorRGBA::White(), -327.0f);
                    }
                }
                const char* const kSpiceOrder[3] = {"natural_spices", "secret_spices", "royal_spices"};
                int spStart = 0;
                for (int i = 0; i < 3; ++i) {
                    if (rule->spicesRequire == kSpiceOrder[i]) { spStart = i; break; }
                }
                const int exactSpices = progression_->GetMaterialCount(*saveData_, rule->spicesRequire);
                if (exactSpices < rule->spicesAmount) {
                    for (int i = spStart; i < 3; ++i) {
                        displaySpices += progression_->GetMaterialCount(*saveData_, kSpiceOrder[i]);
                        if (displaySpices >= rule->spicesAmount && i > spStart) {
                            useEnhancedSpices = true;
                            break;
                        }
                    }
                } else {
                    displaySpices = exactSpices;
                }

                if (text_) {
                    char spCnt[48];
                    std::snprintf(spCnt, sizeof(spCnt), "%d / %d", displaySpices, rule->spicesAmount);
                    DrawTxtStyled(spCnt, 505.0f, 386.0f, 18.0,
                                  displaySpices >= rule->spicesAmount ? 0xFF1F6A2Au : 0xFFB8261Au,
                                  150.0, TextStyleSpec::CleanInk(true, 800, true), -328.0f, true, true);
                    if (useEnhancedSpices) {
                        DrawTxtStyled("使用了高级香料", 505.0f, 410.0f, 14.0, 0xFFC8281Cu,
                                      160.0, TextStyleSpec::CleanInk(true, 700), -328.0f, true, true);
                    }
                }

                if (rule->cloverRequire != "none" && rule->cloverAmount > 0) {
                    if (const MaterialDef* md = progression_->FindMaterial(rule->cloverRequire)) {
                        cloverName = md->name;
                        if (sprites_) {
                            DrawSpr("spr_craft_material", md->iconIndex, 805.0f, 330.0f, 0.88f, 0.88f,
                                    0.0f, ColorRGBA::White(), -327.0f);
                        }
                    }
                    const char* const kCloverOrder[4] = {"clover_1", "clover_2", "clover_3", "clover_4"};
                    int clStart = 0;
                    for (int i = 0; i < 4; ++i) {
                        if (rule->cloverRequire == kCloverOrder[i]) { clStart = i; break; }
                    }
                    const int exactClover = progression_->GetMaterialCount(*saveData_, rule->cloverRequire);
                    if (exactClover < rule->cloverAmount) {
                        for (int i = clStart; i < 4; ++i) {
                            displayClovers += progression_->GetMaterialCount(*saveData_, kCloverOrder[i]);
                            if (displayClovers >= rule->cloverAmount && i > clStart) {
                                useEnhancedClovers = true;
                                break;
                            }
                        }
                    } else {
                        displayClovers = exactClover;
                    }
                    if (text_) {
                        char clCnt[48];
                        std::snprintf(clCnt, sizeof(clCnt), "%d / %d", displayClovers, rule->cloverAmount);
                        DrawTxtStyled(clCnt, 805.0f, 386.0f, 18.0,
                                      displayClovers >= rule->cloverAmount ? 0xFF1F6A2Au : 0xFFB8261Au,
                                      150.0, TextStyleSpec::CleanInk(true, 800, true), -328.0f, true, true);
                        if (useEnhancedClovers) {
                            DrawTxtStyled("使用了高级四叶草", 805.0f, 410.0f, 14.0, 0xFFC8281Cu,
                                          160.0, TextStyleSpec::CleanInk(true, 700), -328.0f, true, true);
                        }
                    }
                } else if (text_) {
                    DrawTxtStyled("无需四叶草", 805.0f, 386.0f, 15.5, 0xFF5A3A14u,
                                  150.0, TextStyleSpec::CleanInk(true, 700), -328.0f, true, true);
                }
            }

            if (text_) {
                char title[160];
                std::snprintf(title, sizeof(title), "%s  [★ %d / 16 星 · %d转]",
                              st.name.c_str(), curMaxStar, curShape);
                DrawTxtStyled(title, 655.0f, 142.0f, 25.0, 0xFFFFE382u, 680.0,
                              TextStyleSpec::Title(true), -328.0f, true, true);

                char cmp1[192];
                char cmp2[192];
                std::snprintf(cmp1, sizeof(cmp1), "耐久 %.0f→%.0f   攻击 %.0f→%.0f",
                              st.hp[static_cast<size_t>(curMaxStar)], st.hp[static_cast<size_t>(nextStar)],
                              st.atk[static_cast<size_t>(curMaxStar)], st.atk[static_cast<size_t>(nextStar)]);
                std::snprintf(cmp2, sizeof(cmp2), "冷却 %.2fs→%.2fs   火苗 %d→%d",
                              static_cast<float>(st.cooldown[static_cast<size_t>(curMaxStar)]) / 60.0f,
                              static_cast<float>(st.cooldown[static_cast<size_t>(nextStar)]) / 60.0f,
                              st.cost[static_cast<size_t>(curMaxStar)],
                              st.cost[static_cast<size_t>(nextStar)]);
                DrawTxtAligned(cmp1, 470.0f, 72.0f, 15.5, 0xFFF5EFE3u, 540.0,
                               TextStyleSpec::Body(true), 0.5f, 0.5f, -328.0f);
                DrawTxtAligned(cmp2, 470.0f, 98.0f, 15.5, 0xFFF5EFE3u, 540.0,
                               TextStyleSpec::Body(true), 0.5f, 0.5f, -328.0f);
            }

            // Deterministic craft status & allowed star cap panel (no fictional 4399 probability/insurance)
            DrawRoundedPanel({340.0f, 558.0f, 630.0f, 134.0f}, 0x26180CE6u, 12.0f, -325.0f);
            if (text_) {
                char capLine[192];
                uint32_t capColor = 0xFFFFE382u;
                if (cannotUpgradeCard) {
                    std::snprintf(capLine, sizeof(capLine), "该卡片无法被强化");
                    capColor = 0xFFFFB56Au;
                } else if (curMaxStar >= ProgressionSystem::kMaxCardStarLevel) {
                    std::snprintf(capLine, sizeof(capLine), "已达最高 16 星满星强化！");
                    capColor = 0xFF9EFF82u;
                } else if (curMaxStar + 1 > allowedMaxStar) {
                    std::snprintf(capLine, sizeof(capLine),
                                  "当前强化上限：★ %d / 16 星（继续通关主线解锁 ★%d 星上限）",
                                  allowedMaxStar, curMaxStar + 1);
                    capColor = 0xFFFFB56Au;
                } else {
                    std::snprintf(capLine, sizeof(capLine),
                                  "当前可强化上限：★ %d / 16 星  ·  满足材料 100%% 确定升星",
                                  allowedMaxStar);
                    capColor = 0xFF9EFF82u;
                }
                DrawTxtStyled(capLine, 655.0f, 586.0f, 17.5, capColor, 596.0,
                              TextStyleSpec::Button(true), -328.0f, true, true);

                char reqDetail[220];
                if (rule) {
                    if (rule->cloverRequire != "none" && rule->cloverAmount > 0) {
                        std::snprintf(reqDetail, sizeof(reqDetail),
                                      "升至 ★%d 星消耗：%s ×%d  +  %s ×%d  +  %d 金币",
                                      nextStar, spiceName.c_str(), rule->spicesAmount,
                                      cloverName.c_str(), rule->cloverAmount, goldNeed);
                    } else {
                        std::snprintf(reqDetail, sizeof(reqDetail),
                                      "升至 ★%d 星消耗：%s ×%d  +  %d 金币（无需四叶草）",
                                      nextStar, spiceName.c_str(), rule->spicesAmount, goldNeed);
                    }
                } else {
                    std::snprintf(reqDetail, sizeof(reqDetail), "点击下方材料图标可将 3 个低阶材料合成为 1 个高阶材料");
                }
                DrawTxtStyled(reqDetail, 655.0f, 626.0f, 16.0, 0xFFF5EFE3u, 596.0,
                              TextStyleSpec::Body(true), -328.0f, true, true);

                const std::string bottomHint = !craftFeedbackMsg_.empty()
                    ? craftFeedbackMsg_
                    : "提示：卡片降星/转职/技能可在背包卡片编辑中无损自由调整";
                DrawTxtStyled(bottomHint, 655.0f, 664.0f, 15.5,
                              !craftFeedbackMsg_.empty() ? craftFeedbackColor_ : 0xFFC8D8EEu,
                              596.0, TextStyleSpec::Body(true), -328.0f, true, true);

                char reqGold[32];
                std::snprintf(reqGold, sizeof(reqGold), "%d", goldNeed);
                DrawTxtAligned(reqGold, 904.0f, 840.0f, 20.0, 0xFFFFE266u, 120.0,
                               TextStyleSpec::HudDigit(false), 1.0f, 0.5f, -328.0f);
            }
        }

        const bool canCraftNow = !cannotUpgradeCard &&
                                 curMaxStar < ProgressionSystem::kMaxCardStarLevel &&
                                 (curMaxStar + 1 <= allowedMaxStar) &&
                                 progression_->CanUpgradeCardStar(*saveData_, selectedCardId_, *catalog_, true);
        const Rect confirmR{520.0f, 720.0f, 270.0f, 76.0f};
        if (sprites_) {
            DrawSpr("spr_craft_confirm_btn", confirmR.Contains(input.mouseX, input.mouseY) ? 1 : 0,
                    confirmR.CenterX(), confirmR.CenterY(), 1.8f, 1.8f, 0.0f,
                    canCraftNow ? ColorRGBA::White() : ColorRGBA{0.72f, 0.72f, 0.75f, 1.0f},
                    -327.0f);
        } else {
            DrawCommonButton(confirmR.CenterX(), confirmR.CenterY(), 1.45f,
                             curMaxStar >= 16 ? "已满 16 星" : "强化升星",
                             confirmR.Contains(input.mouseX, input.mouseY), false, -327.0f, 23.0);
        }

        // Right 7-col Card Grid (displaying each card's unlocked max_level per obj_craft_bg/Draw_0.gml:82)
        const int totalRows = std::max(8, (static_cast<int>(saveData_->cards.size()) + 6) / 7);
        for (int r = 0; r < totalRows; ++r) {
            const float cy = 168.0f + static_cast<float>(r) * 96.0f - scrollY_;
            if (cy < 124.0f || cy > 878.0f) continue;
            for (int c = 0; c < 7; ++c) {
                const float cx = 1140.0f + static_cast<float>(c) * 84.0f;
                if (sprites_) {
                    DrawSpr("spr_package_slot_bg", 0, cx, cy, 0.88f, 0.88f, 0.0f,
                            ColorRGBA::White(), -324.0f);
                }
                const size_t idx = static_cast<size_t>(r * 7 + c);
                if (idx < saveData_->cards.size() && drawCardFn_) {
                    const auto& card = saveData_->cards[idx];
                    const int maxStar = progression_->GetCardMaxStar(*saveData_, card.id);
                    const bool sel = (card.id == selectedCardId_);
                    const bool hov = Rect{cx - 40.0f, cy - 45.0f, 80.0f, 90.0f}.Contains(input.mouseX, input.mouseY);
                    DrawCard(card.id, card.shape, maxStar, cx, cy, 0.245f, -327.0f, false, sel, hov);
                }
            }
        }
        DrawScrollbar(1762.0f, 130.0f, 740.0f, scrollY_, std::max(0.0f, static_cast<float>(totalRows) * 96.0f - 732.0f), -330.0f);
    } else {
        // Deterministic Gem Upgrade Altar (objects/obj_craft_bg/Draw_0.gml button_select == 1)
        const GemDef* gdef = progression_->FindGem(selectedGemId_);
        const bool gemUnlocked = gdef && progression_->IsGemUnlocked(*saveData_, gdef->id);
        const int gemMaxLv = gemUnlocked ? progression_->GetGemMaxLevel(*saveData_, gdef->id) : 0;
        const int allowedGemMax = progression_->GetMaxGemLevelAllowed(*saveData_);
        if (gdef) {
            const int effCap = std::min(allowedGemMax, gdef->maxLevel);
            const GemCraftRule* grule = (gemUnlocked && gemMaxLv < gdef->maxLevel)
                ? progression_->GetGemUpgradeRule(gemMaxLv + 1)
                : nullptr;
            const int goldNeed = grule ? grule->goldAmount : 0;

            if (sprites_) {
                DrawSpr("spr_craft_material_bg", 0, 470.0f, 224.0f, 1.55f, 1.55f, 0.0f, ColorRGBA::White(), -326.0f);
                DrawSpr("spr_package_gem_bg", 0, 470.0f, 342.0f, 1.15f, 1.15f, 0.0f, ColorRGBA::White(), -326.0f);
                DrawSpr(gdef->icon, 0, 470.0f, 342.0f, 1.12f, 1.12f, 0.0f,
                        gemUnlocked ? ColorRGBA::White() : ColorRGBA{0.45f, 0.45f, 0.48f, 0.85f}, -327.0f);
                if (grule) {
                    if (const MaterialDef* cmd = progression_->FindMaterial(grule->crystalRequire)) {
                        DrawSpr("spr_craft_material", cmd->iconIndex, 470.0f, 224.0f, 0.82f, 0.82f,
                                0.0f, ColorRGBA::White(), -327.0f);
                    }
                }
            }
            if (text_) {
                char title[160];
                std::snprintf(title, sizeof(title), "%s  [Lv.%d / %d · 当前允许上限 Lv.%d]",
                              gdef->name.c_str(), gemMaxLv, gdef->maxLevel, effCap);
                DrawTxtStyled(title, 655.0f, 140.0f, 23.0, 0xFFFFE382u, 680.0,
                              TextStyleSpec::Title(true), -328.0f, true, true);
                DrawRoundedPanel({580.0f, 186.0f, 390.0f, 200.0f}, 0x2A1B10E4u, 14.0f, -325.0f);
                std::string reqLine = "镶嵌槽位：" + std::string(WeaponSlotLabel(gdef->slot));
                if (!gemUnlocked) {
                    reqLine += "\n状态：尚未解锁";
                } else if (gemMaxLv >= gdef->maxLevel) {
                    reqLine += "\n状态：已满级（100% 强化完成）";
                } else if (grule) {
                    const MaterialDef* cmd = progression_->FindMaterial(grule->crystalRequire);
                    const char* const kCrystalOrder[3] = {"less_crystal", "middle_crystal", "advanced_crystal"};
                    int cStart = 0;
                    for (int i = 0; i < 3; ++i) {
                        if (grule->crystalRequire == kCrystalOrder[i]) { cStart = i; break; }
                    }
                    int availCrystals = 0;
                    for (int i = cStart; i < 3; ++i) {
                        availCrystals += progression_->GetMaterialCount(*saveData_, kCrystalOrder[i]);
                    }
                    reqLine += "\n升至 Lv." + std::to_string(gemMaxLv + 1) + " 需要：" +
                               (cmd ? cmd->name : grule->crystalRequire) + " " +
                               std::to_string(availCrystals) + "/" + std::to_string(grule->crystalAmount);
                    if (gemMaxLv + 1 > allowedGemMax) {
                        reqLine += "\n（推进主线解锁更高宝石星级上限）";
                    }
                }
                DrawTxtStyled(gdef->description + "\n" + reqLine,
                              598.0f, 202.0f, 17.0, 0xFFF5EFE3u, 354.0,
                              TextStyleSpec::Body(false), -328.0f);

                char reqGold[32];
                std::snprintf(reqGold, sizeof(reqGold), "%d", goldNeed);
                DrawTxtAligned(reqGold, 904.0f, 840.0f, 20.0, 0xFFFFE266u, 120.0,
                               TextStyleSpec::HudDigit(false), 1.0f, 0.5f, -328.0f);
            }
            const auto statLines = progression_->GetGemStatLines(*saveData_, gdef->id, gemMaxLv);
            DrawRoundedPanel({360.0f, 412.0f, 610.0f, 280.0f}, 0x2A1B10E6u, 14.0f, -325.0f);
            if (text_) {
                char statTitle[120];
                std::snprintf(statTitle, sizeof(statTitle), "当前最高星级数值（Lv.%d · 100%% 确定性强化）", gemMaxLv);
                DrawTxtStyled(statTitle, 386.0f, 428.0f, 19.0, 0xFFFFE58Au, 560.0,
                              TextStyleSpec::Button(false), -328.0f);
                for (size_t gi = 0; gi < statLines.size() && gi < 4; ++gi) {
                    DrawTxtStyled(statLines[gi], 386.0f, 468.0f + static_cast<float>(gi) * 34.0f,
                                  19.5, 0xFFF9F2E6u, 560.0,
                                  TextStyleSpec::Body(false), -328.0f);
                }
            }
        }
        const bool canCraftGemNow = gemUnlocked && gdef &&
                                    gemMaxLv < gdef->maxLevel &&
                                    (gemMaxLv + 1 <= allowedGemMax) &&
                                    progression_->CanUpgradeGem(*saveData_, selectedGemId_, true);
        const Rect confirmR{520.0f, 720.0f, 270.0f, 76.0f};
        if (sprites_) {
            DrawSpr("spr_craft_confirm_btn", confirmR.Contains(input.mouseX, input.mouseY) ? 1 : 0,
                    confirmR.CenterX(), confirmR.CenterY(), 1.8f, 1.8f, 0.0f,
                    canCraftGemNow ? ColorRGBA::White() : ColorRGBA{0.72f, 0.72f, 0.75f, 1.0f},
                    -327.0f);
        } else {
            DrawCommonButton(confirmR.CenterX(), confirmR.CenterY(), 1.45f, "强化宝石",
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
            const bool unlocked = progression_->IsGemUnlocked(*saveData_, gems[i].id);
            DrawRoundedPanel(cell, sel ? 0x4D3618EEu : (hov ? 0x352516E0u : 0x23180FD8u), 14.0f, -324.0f);
            if (sprites_) {
                const ColorRGBA tint = unlocked ? ColorRGBA::White() : ColorRGBA{0.45f, 0.45f, 0.48f, 0.85f};
                DrawSpr(gems[i].icon, 0, cell.x + 48.0f, cell.CenterY(), 0.85f, 0.85f, 0.0f,
                        tint, -327.0f);
            }
            if (text_) {
                DrawTxtStyled(gems[i].name, cell.x + 88.0f, cell.y + 18.0f, 17.5,
                              unlocked ? 0xFFFFE58Au : 0xFF9C9488u, 96.0,
                              TextStyleSpec::Button(false), -328.0f);
                char lvStr[32];
                if (unlocked) {
                    std::snprintf(lvStr, sizeof(lvStr), "Lv.%d", progression_->GetGemMaxLevel(*saveData_, gems[i].id));
                } else {
                    std::snprintf(lvStr, sizeof(lvStr), "未解锁");
                }
                DrawTxtStyled(lvStr, cell.x + 88.0f, cell.y + 68.0f, 16.5,
                              unlocked ? 0xFF9EFF82u : 0xFF8C8276u, 96.0,
                              TextStyleSpec::HudDigit(false), -328.0f);
            }
        }
        const int gemRows = static_cast<int>((gems.size() + 2) / 3);
        DrawScrollbar(1762.0f, 130.0f, 740.0f, scrollY_, std::max(0.0f, static_cast<float>(gemRows) * 124.0f - 732.0f), -330.0f);
    }
    EndTabContentAnim();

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
        RequestClose();
        return;
    }

    // 3 tier tabs at x=584, y=205/260/315
    for (int t = 0; t < 3; ++t) {
        const float ty = 205.0f + static_cast<float>(t) * 55.0f;
        if (Rect{390.0f, ty - 22.0f, 388.0f, 44.0f}.Contains(input.mouseX, input.mouseY)) {
            TriggerTabSwitchAnim(cookbookTier_, t);
            cookbookTier_ = t;
            selectedCookbookIdx_ = 0;
            ResetScrollState();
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

    // Equip / Unequip button at (1285, 862)
    if (!list.empty() && Rect{1160.0f, 826.0f, 250.0f, 74.0f}.Contains(input.mouseX, input.mouseY)) {
        const CookbookDef* cb = list[static_cast<size_t>(selectedCookbookIdx_)];
        const bool wasEq = progression_->IsCookbookEquipped(*saveData_, cb->id);
        const int rank = std::clamp(cookbookTier_, 0, 2);
        const int unlockedSlots = progression_->GetUnlockedCookbookSlots(*saveData_, rank);
        const auto& eqIds = saveData_->equippedCookbook[static_cast<size_t>(rank)];
        static constexpr const char* kFragNames[3] = {"铜食谱碎片", "银食谱碎片", "金食谱碎片"};
        if (!wasEq && static_cast<int>(eqIds.size()) >= unlockedSlots) {
            PlayClick(0.60f);
            if (toastFn_) {
                if (unlockedSlots < 2) {
                    toastFn_("食谱槽位未解锁：获取" + std::to_string(unlockedSlots + 1) +
                             "个" + kFragNames[rank] + "以解锁此槽位");
                } else {
                    toastFn_("该品阶最多同时装配 2 道食谱，请先卸下一道再装配！");
                }
            }
            return;
        }
        if (progression_->ToggleCookbook(*saveData_, cb->id)) {
            NotifySaveChanged();
            PlayClick(0.90f);
            if (toastFn_) {
                toastFn_((wasEq ? "已卸下食谱：" : "已装配食谱：") + cb->title);
            }
        } else {
            PlayClick(0.60f);
            if (toastFn_) {
                if (unlockedSlots < 2) {
                    toastFn_("食谱槽位未解锁：获取" + std::to_string(unlockedSlots + 1) +
                             "个" + kFragNames[rank] + "以解锁此槽位");
                } else {
                    toastFn_("该品阶最多同时装配 2 道食谱，请先卸下一道再装配！");
                }
            }
        }
    }
}

void TownPanelsUI::RenderCookbook(const InputState& input, uint64_t appTick) {
    (void)appTick;
    if (!saveData_ || !progression_) return;

    if (sprites_) {
        DrawSpr("spr_cookbook_bg", 0, 960.0f, 540.0f, 0.9f, 0.9f, 0.0f, ColorRGBA::White(), -320.0f);
    }

    const char* tierNames[3] = {"上等佳肴", "秘制佳肴", "极品佳肴"};
    for (int t = 0; t < 3; ++t) {
        const float ty = 205.0f + static_cast<float>(t) * 55.0f;
        const bool active = (cookbookTier_ == t);
        if (sprites_) {
            DrawSpr("spr_cookbook_select_btn", active ? 1 : 0, 584.0f, ty, 0.92f, 0.92f, 0.0f,
                                 ColorRGBA::White(), -325.0f);
        }
        if (text_) {
            DrawTxtStyled(tierNames[t], 584.0f, ty, 20.5, active ? 0xFFFFE584u : 0xFFF5ECE0u,
                                  320.0, TextStyleSpec::Button(true), -327.0f, true, true);
        }
    }

    BeginTabContentAnim();
    const auto list = FilteredCookbooks();
    selectedCookbookIdx_ = std::clamp(selectedCookbookIdx_, 0, std::max(0, static_cast<int>(list.size()) - 1));
    for (size_t i = 0; i < list.size(); ++i) {
        const float ry = 392.0f + static_cast<float>(i) * 76.0f - scrollY_;
        if (ry < 355.0f || ry > 890.0f) continue;
        const CookbookDef* cb = list[i];
        const bool sel = (static_cast<int>(i) == selectedCookbookIdx_);
        const bool eq = progression_->IsCookbookEquipped(*saveData_, cb->id);

        if (sprites_) {
            DrawSpr("spr_cookbook_list_btn", sel ? 1 : 0, 584.0f, ry, 0.95f, 1.05f, 0.0f,
                                 ColorRGBA::White(), -325.0f);
            DrawSpr("spr_cookbook_icon", std::clamp(cb->icon, 0, 36), 432.0f, ry,
                                 1.15f, 1.15f, 0.0f, ColorRGBA::White(), -327.0f);
        }
        if (text_) {
            DrawTxtStyled(cb->title + (eq ? "  [已装配]" : ""), 468.0f, ry - 24.0f, 19.0,
                                  eq ? 0xFF9EFF82u : 0xFFFFF5E2u, 295.0, TextStyleSpec::Button(false), -328.0f);
            DrawTxtStyled(cb->tinyDesc, 468.0f, ry + 3.0f, 16.5,
                                  0xFFE0D5C5u, 295.0, TextStyleSpec::Body(false), -328.0f);
        }
    }
    DrawScrollbar(808.0f, 360.0f, 525.0f, scrollY_, std::max(0.0f, static_cast<float>(list.size()) * 76.0f - 524.0f), -330.0f);

    // Right Detail & Active Equipped Summary (upstream obj_cookbook_bg/Draw_0.gml:22-66)
    if (text_) {
        const int rank = std::clamp(cookbookTier_, 0, 2);
        const int unlockedSlots = progression_->GetUnlockedCookbookSlots(*saveData_, rank);
        static constexpr const char* kFragNames[3] = {"铜食谱碎片", "银食谱碎片", "金食谱碎片"};
        const auto& eqIds = saveData_->equippedCookbook[static_cast<size_t>(rank)];
        for (int slot = 0; slot < 2; ++slot) {
            const float sy = (slot == 0) ? 280.0f : 565.0f;
            if (slot >= unlockedSlots) {
                DrawTxtStyled("食谱槽位未解锁", 1185.0f, sy - 22.0f, 21.5, 0xFF7A3A18u,
                              390.0, TextStyleSpec::InkOnLight(false), -328.0f);
                const std::string unlockTip =
                    "获取" + std::to_string(slot + 1) + "个" + kFragNames[rank] + "以解锁此槽位";
                DrawTxtStyled(unlockTip, 1185.0f, sy + 14.0f, 18.0, 0xFF8C5428u,
                              390.0, TextStyleSpec::InkOnLight(false), -328.0f);
                continue;
            }
            if (slot < static_cast<int>(eqIds.size())) {
                if (const CookbookDef* eqCb = progression_->FindCookbook(eqIds[static_cast<size_t>(slot)])) {
                    if (sprites_) {
                        DrawSpr("spr_cookbook_icon", std::clamp(eqCb->icon, 0, 36),
                                             1110.0f, sy, 1.75f, 1.75f, 0.0f, ColorRGBA::White(), -327.0f);
                    }
                    DrawTxtStyled(eqCb->title, 1185.0f, sy - 42.0f, 23.0, 0xFF4C2E0Eu,
                                          390.0, TextStyleSpec::InkOnLight(false), -328.0f);
                    DrawTxtStyled(eqCb->desc, 1185.0f, sy - 4.0f, 18.5, 0xFF6B441Cu,
                                          390.0, TextStyleSpec::InkOnLight(false), -328.0f);
                    continue;
                }
            }
            DrawTxtStyled("未装配食谱", 1185.0f, sy - 22.0f, 21.0, 0xFF7A5A36u,
                                  380.0, TextStyleSpec::InkOnLight(false), -328.0f);
            DrawTxtStyled("在左侧食谱列表中装配食谱", 1185.0f, sy + 14.0f, 17.5,
                                  0xFF8C6B46u, 385.0, TextStyleSpec::InkOnLight(false), -328.0f);
        }

        if (!list.empty()) {
            const CookbookDef* cur = list[static_cast<size_t>(selectedCookbookIdx_)];
            const bool isEq = progression_->IsCookbookEquipped(*saveData_, cur->id);
            DrawTxtStyled("当前选中：" + cur->title + "\n加成效果：" + cur->desc,
                                  1008.0f, 724.0f, 19.0, 0xFFFFE694u, 558.0, TextStyleSpec::Body(false), -328.0f);
            DrawTxtStyled("每品阶最多装配 2 道食谱", 1008.0f, 810.0f, 17.0,
                                  0xFF8C6B46u, 558.0, TextStyleSpec::CleanInk(false, 600), -328.0f);

            const Rect actBtn{1160.0f, 826.0f, 250.0f, 68.0f};
            const bool actHov = actBtn.Contains(input.mouseX, input.mouseY);
            if (sprites_) {
                DrawSpr(isEq ? "spr_cookbook_cancel_btn" : "spr_cookbook_equip_btn",
                                     actHov ? 1 : 0, actBtn.CenterX(), actBtn.CenterY(),
                                     0.9f, 0.9f, 0.0f, ColorRGBA::White(), -327.0f);
            } else {
                DrawCommonButton(actBtn.CenterX(), actBtn.CenterY(), 1.38f,
                                 isEq ? "卸下该食谱" : "装配该食谱",
                                 actHov, false, -327.0f, 22.0);
            }
        }
    }

    EndTabContentAnim();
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
        if (t.type != want) continue;
        if (saveData_ && !progression_->IsTaskUnlocked(*saveData_, t.id)) continue;
        out.push_back(&t);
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
        RequestClose();
        return;
    }

    // 3 task category tabs at x=560, y=250/305/360
    for (int t = 0; t < 3; ++t) {
        const float ty = 250.0f + static_cast<float>(t) * 55.0f;
        if (Rect{395.0f, ty - 22.0f, 330.0f, 44.0f}.Contains(input.mouseX, input.mouseY)) {
            TriggerTabSwitchAnim(taskTab_, t);
            taskTab_ = t;
            selectedTaskIdx_ = 0;
            ResetScrollState();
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
        DrawSpr("spr_task_bg", 0, 960.0f, 540.0f, 0.9f, 0.9f, 0.0f, ColorRGBA::White(), -320.0f);
    }

    const char* tabLabels[3] = {"主线任务", "支线任务", "挑战任务"};
    for (int t = 0; t < 3; ++t) {
        const float ty = 250.0f + static_cast<float>(t) * 55.0f;
        const bool active = (taskTab_ == t);
        if (sprites_) {
            DrawSpr("spr_task_select_btn", active ? 1 : 0, 560.0f, ty, 1.0f, 1.1f, 0.0f,
                                 ColorRGBA::White(), -325.0f);
        }
        if (text_) {
            DrawTxtStyled(tabLabels[t], 560.0f, ty, 20.5, active ? 0xFFFFE584u : 0xFFF5ECE0u,
                                  280.0, TextStyleSpec::Button(true), -327.0f, true, true);
        }
        if (taskCatRedDots_[static_cast<size_t>(t)]) {
            const float dotX = 698.0f;
            const float dotY = ty - 12.0f;
            DrawRoundedPanel({dotX - 10.0f, dotY - 10.0f, 20.0f, 20.0f}, 0x680A0AFFu, 10.0f, -329.0f);
            DrawRoundedPanel({dotX - 7.5f, dotY - 7.5f, 15.0f, 15.0f}, 0xE82A22FFu, 7.5f, -330.0f);
        }
    }

    BeginTabContentAnim();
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
            DrawSpr("spr_task_line_bg", sel ? 1 : 0, 560.0f, ry, 1.12f, 1.35f, 0.0f,
                                 ColorRGBA::White(), -325.0f);
            const int stateIdx = claimed ? 3 : (ready ? 2 : 0);
            DrawSpr("spr_task_state", stateIdx, 786.0f, ry - 8.0f, 1.35f, 1.35f, 0.0f,
                                 ColorRGBA::White(), -327.0f);
            DrawSpr("spr_task_split", 1, 560.0f, ry + 31.0f, 1.6f, 1.6f, 0.0f,
                                 ColorRGBA::White(), -326.0f);
        }
        if (text_) {
            const std::string prefix = claimed ? "[已领] " : (ready ? "[可领] " : "");
            const uint32_t col = claimed ? 0xFFB8AFA0u : (ready ? 0xFF9EFF82u : 0xFFFFF5E2u);
            DrawTxtStyled(prefix + td->title, 405.0f, ry - 12.0f, 18.0, col, 310.0,
                                  TextStyleSpec::Button(false), -328.0f);
        }
    }
    DrawScrollbar(768.0f, 398.0f, 526.0f, scrollY_, std::max(0.0f, static_cast<float>(list.size()) * 54.0f - 522.0f), -330.0f);

    if (!list.empty() && text_) {
        const TaskDef* td = list[static_cast<size_t>(selectedTaskIdx_)];
        const bool claimed = progression_->IsTaskClaimed(*saveData_, td->id);
        const bool ready = !claimed && progression_->IsTaskCompletable(*saveData_, td->id);

        DrawTxtStyled(td->title, 1255.0f, 192.0f, 27.0, 0xFF4A2E10u, 600.0,
                              TextStyleSpec::InkOnLight(true), -328.0f, true, true);
        DrawTxtStyled(td->desc, 912.0f, 240.0f, 20.0, 0xFF5A3916u, 640.0,
                              TextStyleSpec::InkOnLight(false), -328.0f);

        // Upstream obj_task_bg/Draw_0.gml:33-40 red reset warning lines for singleGame & oneshot tasks
        if (td->singleGame) {
            DrawTxtStyled("!单局游戏内完成全部任务目标否则重置进度", 912.0f, 452.0f, 18.5,
                          0xFFD92418u, 640.0, TextStyleSpec::CleanInk(false, 700), -328.0f);
        } else if (td->oneshot) {
            DrawTxtStyled("!任务过程中如果中途退出或游戏失败则重置进度", 912.0f, 452.0f, 18.5,
                          0xFFD92418u, 640.0, TextStyleSpec::CleanInk(false, 700), -328.0f);
        }

        const auto prog = progression_->GetTaskRequirementProgress(*saveData_, td->id);
        for (size_t r = 0; r < td->requirements.size() && r < 5; ++r) {
            const int curP = (r < prog.size()) ? prog[r].first : 0;
            const int reqP = (r < prog.size()) ? prog[r].second : td->requirements[r].require;
            char reqLine[196];
            std::snprintf(reqLine, sizeof(reqLine), "• %s （%d / %d）",
                          td->requirements[r].desc.c_str(), curP, reqP);
            DrawTxtStyled(reqLine, 912.0f, 495.0f + static_cast<float>(r) * 34.0f, 19.0,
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
            DrawTxtStyled(rwLine, 912.0f, 718.0f + static_cast<float>(rw) * 32.0f, 19.5,
                                  0xFF8C4B0Eu, 620.0, TextStyleSpec::InkOnLight(false), -328.0f);
        }

        if (claimed && sprites_) {
            DrawSpr("spr_task_complete", 0, 1450.0f, 340.0f, 1.0f, 1.0f, 0.0f, ColorRGBA::White(), -329.0f);
        }

        const Rect claimR{1140.0f, 898.0f, 240.0f, 68.0f};
        const bool claimHov = claimR.Contains(input.mouseX, input.mouseY);
        if (sprites_) {
            if (ready) {
                DrawSpr("spr_task_claim_btn", claimHov ? 1 : 0,
                                     claimR.CenterX(), claimR.CenterY(), 1.8f, 1.8f, 0.0f,
                                     ColorRGBA::White(), -328.0f);
            } else {
                DrawSpr("spr_task_claim_btn_disabled", 0,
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

    EndTabContentAnim();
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
    const int actualRows = std::max(5, (totalCount + cols - 1) / cols);
    const float maxScroll = std::max(0.0f, static_cast<float>(actualRows) * rowStep - leftGrid.h + 30.0f);
    bool suppressTap = false;
    HandleScrollArea(input, leftGrid, 932.0f, 148.0f, 760.0f, maxScroll, suppressTap);

    if (!input.leftPressed || suppressTap) return;

    if (HitCloseButton(1760.0f, 140.0f, input)) {
        PlayClick();
        RequestClose();
        return;
    }

    // 3 Encyclopedia category tabs at y=85 (v3.2.0: reset scroll state on tab switch!)
    const float tabXs[3] = {250.0f, 510.0f, 770.0f};
    for (int t = 0; t < 3; ++t) {
        if (Rect{tabXs[t] - 118.0f, 54.0f, 236.0f, 62.0f}.Contains(input.mouseX, input.mouseY)) {
            TriggerTabSwitchAnim(infoTab_, t);
            infoTab_ = t;
            infoSelectedIdx_ = 0;
            ResetScrollState();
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
    (void)appTick;
    if (!catalog_ || !progression_) return;

    if (sprites_) {
        DrawSpr("spr_info_island_bg_1", 0, 530.0f, 540.0f, 0.45f, 0.45f, 0.0f, ColorRGBA::White(), -320.0f);
        DrawSpr("spr_info_island_bg_2", 0, 1380.0f, 540.0f, 1.8f, 1.8f, 0.0f, ColorRGBA::White(), -320.0f);

        const char* tabSprs[3] = {"spr_info_island_select_btn_1", "spr_info_island_select_btn_2", "spr_info_island_select_btn_3"};
        const float tabXs[3] = {250.0f, 510.0f, 770.0f};
        for (int t = 0; t < 3; ++t) {
            DrawSpr(tabSprs[t], infoTab_ == t ? 1 : 0, tabXs[t], 85.0f, 1.65f, 1.65f, 0.0f,
                                 ColorRGBA::White(), -325.0f);
        }
    }

    // Upstream obj_info_island_bg draws static subimage 0 for card & enemy encyclopedia portraits.
    const int animF = 0;

    BeginTabContentAnim();
    if (infoTab_ == 0) {
        const auto& cards = catalog_->GetCards();
        const int cardRows = std::max(5, (static_cast<int>(cards.size()) + 3) / 4);
        for (int r = 0; r < cardRows; ++r) {
            const float cy = 232.0f + static_cast<float>(r) * 186.0f - scrollY_;
            if (cy < 155.0f || cy > 885.0f) continue;
            for (int c = 0; c < 4; ++c) {
                const float cx = 236.0f + static_cast<float>(c) * 188.0f;
                const int idx = r * 4 + c;
                const bool sel = (idx < static_cast<int>(cards.size()) && idx == infoSelectedIdx_);
                if (sprites_) {
                    DrawSpr("spr_info_island_info_bg", sel ? 1 : 0, cx, cy, 0.66f, 0.62f, 0.0f,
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
                DrawCard(cards[i].id, 0, 0, cx, cy - 10.0f, 0.28f, -327.0f, false, false, hov);
            }
            if (text_) {
                DrawTxtStyled(cards[i].GetShape(0).name, cx, cy + 66.0f, 16.5,
                                      sel ? 0xFFFFE382u : 0xFFF5EFE2u, 164.0, TextStyleSpec::Button(true), -328.0f, true, true);
            }
        }
        DrawScrollbar(932.0f, 148.0f, 760.0f, scrollY_, std::max(0.0f, static_cast<float>(cardRows) * 186.0f - 750.0f), -330.0f);

        // Right Showcase for Selected Card (upstream obj_info_island_bg/Draw_0.gml:170, 185-190)
        if (!cards.empty() && text_) {
            const CardDef& cd = cards[static_cast<size_t>(std::clamp(infoSelectedIdx_, 0, static_cast<int>(cards.size()) - 1))];
            const int sh = std::clamp(infoPreviewShape_, 0, std::max(0, static_cast<int>(cd.shapes.size()) - 1));
            const int stIdx = std::clamp(infoPreviewStar_, 0, 16);
            const int sk = std::clamp(infoPreviewSkill_, 0, 8);
            const CardShapeStats& st = cd.GetShape(sh);
            const float skRatio = (sk > 0) ? cd.ComputeSkillRatio(sk) : 1.0f;

            float effAtk = st.atk[static_cast<size_t>(stIdx)];
            float effHp = st.hp[static_cast<size_t>(stIdx)];
            const int effCost = st.cost[static_cast<size_t>(stIdx)];
            float effCooldownFrames = static_cast<float>(st.cooldown[static_cast<size_t>(stIdx)]);
            float effCycleFrames = static_cast<float>(st.cycle[static_cast<size_t>(stIdx)]);
            if (sk > 0) {
                if (cd.skillField == "atk") effAtk = std::max(0.0f, effAtk * skRatio);
                else if (cd.skillField == "hp") effHp = std::max(1.0f, effHp * skRatio);
                else if (cd.skillField == "cooldown") effCooldownFrames = std::max(30.0f, std::round(effCooldownFrames * skRatio));
                else if (cd.skillField == "cycle") effCycleFrames = std::max(6.0f, std::round(effCycleFrames * skRatio));
            }
            std::string sunStr = "无";
            if (cd.skillField == "flame_produce") {
                const int flameVal = static_cast<int>(std::lround(cd.skillValues[static_cast<size_t>(sk)]));
                sunStr = std::to_string(flameVal);
            } else if (cd.id == "chili_powder") {
                static constexpr int kChiliFlameProduce[17] = {
                    25, 26, 27, 28, 29, 30, 31, 32, 33, 35, 37, 39, 41, 44, 48, 52, 56
                };
                sunStr = std::to_string(kChiliFlameProduce[stIdx]);
            }

            if (drawCardFn_) {
                DrawCard(cd.id, sh, stIdx, 1105.0f, 255.0f, 0.42f, -327.0f, false, true, true);
            }

            DrawTxtStyled(st.name, 1220.0f, 152.0f, 28.0, 0xFFFFE382u, 420.0, TextStyleSpec::Title(false), -328.0f);
            char viewHeader[160];
            std::snprintf(viewHeader, sizeof(viewHeader),
                          "当前查看数值：星级：%d，转职：%d，技能：%d",
                          stIdx, sh, sk);
            DrawTxtStyled(viewHeader, 1220.0f, 200.0f, 18.5, 0xFFE8E0D2u, 400.0, TextStyleSpec::Body(false), -328.0f);

            DrawCommonButton(1690.0f, 215.0f, 0.75f, "编辑",
                             Rect{1630.0f, 188.0f, 120.0f, 54.0f}.Contains(input.mouseX, input.mouseY),
                             false, -326.0f, 19.0);

            DrawRoundedPanel({1012.0f, 368.0f, 736.0f, 150.0f}, 0x22160CE6u, 16.0f, -325.0f);
            char statLines[360];
            std::snprintf(statLines, sizeof(statLines),
                          "攻击力：%.0f     |     生命值：%.0f     |     能量消耗：%d\n"
                          "攻击间隔：%.2f 秒     |     冷却时间：%.1f 秒     |     火苗产量：%s\n"
                          "射程范围：%.0f     |     技能等级：Lv.%d",
                          effAtk,
                          effHp,
                          effCost,
                          effCycleFrames / 60.0f,
                          effCooldownFrames / 60.0f,
                          sunStr.c_str(),
                          st.range[static_cast<size_t>(stIdx)],
                          sk);
            DrawTxtStyled(statLines, 1036.0f, 386.0f, 19.5, 0xFFF5EFE3u, 690.0, TextStyleSpec::Body(false), -328.0f);

            DrawRoundedPanel({1012.0f, 536.0f, 736.0f, 384.0f}, 0x22160CE0u, 16.0f, -325.0f);
            std::string lore = progression_->GetCardInfoDescription(cd.id);
            if (lore.empty()) lore = st.description;
            DrawTxtStyled(lore, 1036.0f, 558.0f, 19.5, 0xFFEAE2D4u, 688.0, TextStyleSpec::Body(false), -328.0f);
        }
    } else if (infoTab_ == 1) {
        const auto& enemies = catalog_->GetEnemies();
        const int enemyRows = std::max(5, (static_cast<int>(enemies.size()) + 3) / 4);
        for (int r = 0; r < enemyRows; ++r) {
            const float cy = 232.0f + static_cast<float>(r) * 186.0f - scrollY_;
            if (cy < 155.0f || cy > 885.0f) continue;
            for (int c = 0; c < 4; ++c) {
                const float cx = 236.0f + static_cast<float>(c) * 188.0f;
                const int idx = r * 4 + c;
                const bool sel = (idx < static_cast<int>(enemies.size()) && idx == infoSelectedIdx_);
                if (sprites_) {
                    DrawSpr("spr_info_island_info_bg", sel ? 1 : 0, cx, cy, 0.66f, 0.62f, 0.0f,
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
                DrawSpr(ed.spriteName, sel ? animF : 0, cx, cy + 16.0f, sc, sc, 0.0f,
                                     ColorRGBA::White(), -327.0f);
            }
            if (text_) {
                DrawTxtStyled(ed.name, cx, cy + 66.0f, 16.0,
                                      isBoss ? 0xFFFF9E8Au : (sel ? 0xFFFFE382u : 0xFFF5EFE2u),
                                      164.0, TextStyleSpec::Button(true), -328.0f, true, true);
            }
        }
        DrawScrollbar(932.0f, 148.0f, 760.0f, scrollY_, std::max(0.0f, static_cast<float>(enemyRows) * 186.0f - 750.0f), -330.0f);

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
                DrawSpr(ed.spriteName, animF, 1125.0f, 290.0f, sc, sc, 0.0f,
                                     ColorRGBA::White(), -327.0f);
            }

            DrawTxtStyled((isBoss ? "[BOSS] " : "[鼠军] ") + ed.name, 1256.0f, 168.0f, 28.0,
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
            DrawTxtStyled(eStats, 1256.0f, 224.0f, 19.5, 0xFFF5EFE3u, 490.0, TextStyleSpec::Body(false), -328.0f);

            DrawRoundedPanel({1012.0f, 392.0f, 736.0f, 526.0f}, 0x22160CE0u, 16.0f, -325.0f);
            std::string lore = progression_->GetEnemyInfoDescription(ed.id);
            if (lore.empty()) lore = ed.description.empty() ? "美味大陆鼠军精锐，合理搭配减速与范围火力即可克敌制胜。" : ed.description;
            DrawTxtStyled(lore, 1036.0f, 416.0f, 19.5, 0xFFEAE2D4u, 688.0, TextStyleSpec::Body(false), -328.0f);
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
                DrawSprStretched(le->sprite, 0, cell.x + 10.0f, cell.y + 12.0f, 152.0f, 94.0f,
                                              ColorRGBA::White(), -327.0f,
                                              ShaderMode::ClipRRect, cell.x + 10.0f, cell.y + 12.0f, 152.0f, 94.0f, 10.0f);
            }
            if (text_) {
                DrawTxtStyled(le->name, cell.x + 174.0f, cell.y + 24.0f, 20.0,
                                      sel ? 0xFFFFE382u : 0xFFFFF6E6u, 178.0, TextStyleSpec::Button(false), -328.0f);
                DrawTxtStyled("点击查看情报", cell.x + 174.0f, cell.y + 68.0f, 16.5,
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
                    DrawSprStretched(le->sprite, 0, 1018.0f, 158.0f, 724.0f, 360.0f,
                                                  ColorRGBA::White(), -327.0f,
                                                  ShaderMode::ClipRRect, 1018.0f, 158.0f, 724.0f, 360.0f, 18.0f);
                }
                DrawTxtStyled(le->name, 1024.0f, 542.0f, 28.0, 0xFFFFE382u, 700.0,
                                      TextStyleSpec::Title(false), -328.0f);
                DrawRoundedPanel({1018.0f, 592.0f, 724.0f, 324.0f}, 0x22160CE0u, 16.0f, -325.0f);
                DrawTxtStyled(le->description, 1042.0f, 608.0f, 18.5, 0xFFEAE2D4u, 676.0,
                                      TextStyleSpec::Body(false), -328.0f);
                if (!infoRewardLines_.empty()) {
                    DrawTxtStyled("首通奖励", 1042.0f, 716.0f, 21.0, 0xFFB08A58u, 676.0,
                                          TextStyleSpec::Button(false), -328.0f);
                    for (size_t ri = 0; ri < infoRewardLines_.size() && ri < 7; ++ri) {
                        DrawTxtStyled(infoRewardLines_[ri], 1042.0f,
                                              742.0f + static_cast<float>(ri) * 22.0f, 17.5,
                                              0xFFF9F2E6u, 676.0,
                                              TextStyleSpec::Body(false), -328.0f);
                    }
                }
            }
        }
    }

    EndTabContentAnim();

    // Original obj_info_island_edit_menu: adjust preview star / shape / skill.
    if (infoEditMenuOpen_) {
        DrawRoundedPanel({0.0f, 0.0f, kLogicalWidth, kLogicalHeight}, 0x00000080u, 0.0f, -400.0f);
        if (sprites_) {
            DrawSpr("spr_pause_menu", 0, 960.0f, 540.0f, 1.8f, 1.8f, 0.0f,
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
            DrawTxtStyled("情报信息编辑", 960.0f, 378.0f, 30.0, 0xFFFFF6E6u,
                                  420.0, TextStyleSpec::Title(true), -415.0f, true, true);
        }
        const char* rowLabels[3] = {"星级", "转职", "技能"};
        const int rowValues[3] = {infoPreviewStar_, infoPreviewShape_, infoPreviewSkill_};
        const float rowYs[3] = {460.0f, 540.0f, 620.0f};
        const float btnXs[4] = {760.0f, 830.0f, 1090.0f, 1160.0f};
        const char* btnLabels[4] = {"0", "-", "+", "MAX"};
        for (int row = 0; row < 3; ++row) {
            if (text_) {
                DrawTxtStyled(rowLabels[row], 704.0f, rowYs[row], 22.0, 0xFFFFF5E2u,
                                      70.0, TextStyleSpec::Button(true), -415.0f);
            }
            DrawRoundedPanel({892.0f, rowYs[row] - 19.0f, 136.0f, 38.0f}, 0x1D130BE6u, 10.0f, -415.0f);
            if (text_) {
                const int maxVal = (row == 0) ? 16 : ((row == 1) ? maxShape : skillCap);
                char valBuf[32];
                std::snprintf(valBuf, sizeof(valBuf), "%d/%d", rowValues[row], maxVal);
                DrawTxtStyled(valBuf, 960.0f, rowYs[row], 19.0, 0xFFFFF5E2u,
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

    auto hasStageId = [&](const std::string& id) {
        for (const auto& s : labStages_) {
            if (s.id == id) return true;
        }
        return false;
    };

    auto addStage = [&](const std::string& id, const std::string& title,
                        const std::string& sub, const std::string& jsonStr) {
        if (hasStageId(id)) return;
        LabStageEntry e{};
        e.id = id;
        e.rawJson = jsonStr;
        e.author = ExtractJsonStringField(jsonStr, "author", false);
        e.description = ExtractJsonStringField(jsonStr, "desc", false);
        std::string err;
        e.valid = progression_->LoadCustomLevelFromJson(jsonStr, *catalog_, e.parsedCfg, &err);
        if (!e.valid) return;

        e.title = !title.empty() ? title : (!e.parsedCfg.levelName.empty() ? e.parsedCfg.levelName : id);
        if (!sub.empty()) {
            e.subtitle = sub;
        } else if (!e.author.empty() && !e.description.empty()) {
            e.subtitle = "作者：" + e.author + " · " + e.description;
        } else if (!e.author.empty()) {
            e.subtitle = "作者：" + e.author;
        } else if (!e.description.empty()) {
            e.subtitle = e.description;
        } else {
            e.subtitle = "猫博士实验室关卡 · 共 " + std::to_string(e.parsedCfg.totalWaves) + " 波";
        }
        labStages_.push_back(std::move(e));
    };

    addStage("lab_builtin_1", "工坊精选 1：美味实验室标准试炼",
             "内置 JSON 自定义模版 · 白天水陆混合战", ProgressionSystem::BuildSampleLaboratoryLevelJson());
    addStage("lab_builtin_2", "工坊精选 2：熔岩与深海交响",
             "跨章节混合鼠潮 · BOSS 烈焰金刚坐镇", BuildVolcanicUnderseaCustomJson());
    addStage("lab_builtin_3", "工坊精选 3：八章全明星沙漠决战",
             "沙尘暴环境 · 终极 BOSS 阿努比斯鼠降临", BuildDesertAllStarCustomJson());

    // 1. Sandbox writable directories: custom_levels/*.json & laboratory/*.json
    if (fs_ && !fs_->GetWritableDir().empty()) {
        const std::string customDir = fs_->GetWritableDir() + "/custom_levels";
        for (const auto& fname : ListJsonFilesInDirPosix(customDir)) {
            std::string diskJson;
            if (!ReadTextFilePosix(customDir + "/" + fname, diskJson)) continue;
            if (fname == "workshop_custom_1.json") {
                addStage("lab_disk_custom", "本地沙箱关卡：workshop_custom_1.json",
                         "读取自沙箱 filesDir/custom_levels/ · 可自由编辑导入", diskJson);
            } else {
                addStage("lab_custom:" + fname, "", "本地自定义关卡 (" + fname + ")", diskJson);
            }
        }
        const std::string sandboxLabDir = fs_->GetWritableDir() + "/laboratory";
        for (const auto& fname : ListJsonFilesInDirPosix(sandboxLabDir)) {
            std::string diskJson;
            if (ReadTextFilePosix(sandboxLabDir + "/" + fname, diskJson)) {
                addStage("lab_sandbox:" + fname, "", "", diskJson);
            }
        }
    }

    // 2. Bundled rawfile assets (data/laboratory/*.json or laboratory/*.json) if present in fs_
    if (fs_) {
        static constexpr const char* kKnownUpstreamLabFiles[] = {
            "baiguiyexing.json",
            "shendianjihui.json",
            "tower-7-2_hard.json",
            "tower-9-2_hard.json",
            "tower-30-2_hard_a.json",
            "tower-32-2_hard.json",
            "tower-34-2_hard_a.json",
            "tower-35-2_hard.json",
            "tower-35-2_hard_a.json",
        };
        for (const char* fname : kKnownUpstreamLabFiles) {
            std::vector<uint8_t> rawBytes;
            if ((fs_->ReadRawFile(std::string("data/laboratory/") + fname, rawBytes) ||
                 fs_->ReadRawFile(std::string("laboratory/") + fname, rawBytes)) &&
                !rawBytes.empty()) {
                std::string assetJson(reinterpret_cast<const char*>(rawBytes.data()), rawBytes.size());
                addStage(std::string("lab_upstream:") + fname, "", "", assetJson);
            }
        }
    }

    // 3. Upstream datafiles/laboratory/*.json directory discovery
    static constexpr const char* kUpstreamLabDirs[] = {
        "datafiles/laboratory",
        "../datafiles/laboratory",
        "../../datafiles/laboratory",
    };
    for (const char* dirCandidate : kUpstreamLabDirs) {
        const auto files = ListJsonFilesInDirPosix(dirCandidate);
        if (files.empty()) continue;
        for (const auto& fname : files) {
            std::string diskJson;
            if (ReadTextFilePosix(std::string(dirCandidate) + "/" + fname, diskJson)) {
                addStage("lab_upstream:" + fname, "", "", diskJson);
            }
        }
        break;
    }

    selectedLabIdx_ = std::clamp(selectedLabIdx_, 0, std::max(0, static_cast<int>(labStages_.size()) - 1));
    ResetScrollState();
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
    const LabListLayout layout = GetLabListLayout(labStages_.size());
    const int totalRows = (static_cast<int>(labStages_.size()) + layout.cols - 1) / std::max(1, layout.cols);
    const Rect listArea{224.0f, 160.0f, 752.0f, 678.0f};
    const float maxScroll = (layout.cols > 1)
        ? std::max(0.0f, static_cast<float>(totalRows) * layout.stepY - 620.0f)
        : 0.0f;
    bool suppressTap = false;
    HandleScrollArea(input, listArea, 992.0f, 174.0f, 636.0f, maxScroll, suppressTap);

    if (!input.leftPressed || suppressTap) return;

    if (HitCloseButton(1692.0f, 94.0f, input)) {
        PlayClick();
        RequestClose();
        return;
    }

    if (listArea.Contains(input.mouseX, input.mouseY)) {
        for (size_t i = 0; i < labStages_.size(); ++i) {
            const int col = static_cast<int>(i) % layout.cols;
            const int rowIdx = static_cast<int>(i) / layout.cols;
            const float ix = layout.startX + static_cast<float>(col) * layout.stepX;
            const float iy = layout.startY + static_cast<float>(rowIdx) * layout.stepY - scrollY_;
            if (iy < 152.0f || (iy + layout.itemH) > 844.0f) continue;
            const Rect itemRect{ix, iy, layout.itemW, layout.itemH};
            if (itemRect.Contains(input.mouseX, input.mouseY)) {
                selectedLabIdx_ = static_cast<int>(i);
                PlayClick();
                return;
            }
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
            const auto& st = labStages_[static_cast<size_t>(
                std::clamp(selectedLabIdx_, 0, static_cast<int>(labStages_.size()) - 1))];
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
            if (labStages_[i].id == "lab_disk_custom" ||
                labStages_[i].id.compare(0, 11, "lab_custom:") == 0) {
                selectedLabIdx_ = static_cast<int>(i);
                const int rowIdx = static_cast<int>(i) / std::max(1, layout.cols);
                scrollTargetY_ = scrollY_ = std::clamp(
                    static_cast<float>(std::max(0, rowIdx - 1)) * layout.stepY, 0.0f, maxScroll);
                found = true;
                break;
            }
        }
        if (toastFn_) toastFn_(found ? "已定位至本地沙箱自定义关卡" : "暂无本地自定义关卡，点击左下角创建按钮生成");
        return;
    }
    if (Rect{1485.0f, 840.0f, 150.0f, 130.0f}.Contains(input.mouseX, input.mouseY)) {
        RebuildLabStages();
        PlayClick();
        if (toastFn_) toastFn_("已刷新实验室关卡列表（共 " + std::to_string(labStages_.size()) + " 关）");
        return;
    }
}

void TownPanelsUI::RenderLaboratory(const InputState& input, uint64_t appTick) {
    (void)appTick;
    // spr_laboratory_bg is 951x601 with origin (0,0) -> @1.62f = 1540.6 x 973.6 centered at (190, 53)
    if (sprites_) {
        DrawSpr("spr_laboratory_bg", 0, 190.0f, 53.0f, 1.62f, 1.62f, 0.0f, ColorRGBA::White(), -320.0f);
    } else {
        DrawRoundedPanel({190.0f, 53.0f, 1540.0f, 974.0f}, 0x1F2736F4u, 24.0f, -320.0f);
    }

    const LabListLayout layout = GetLabListLayout(labStages_.size());
    const float sc = layout.scale;
    const int totalRows = (static_cast<int>(labStages_.size()) + layout.cols - 1) / std::max(1, layout.cols);
    const float maxScroll = (layout.cols > 1)
        ? std::max(0.0f, static_cast<float>(totalRows) * layout.stepY - 620.0f)
        : 0.0f;

    for (size_t i = 0; i < labStages_.size(); ++i) {
        const int col = static_cast<int>(i) % layout.cols;
        const int rowIdx = static_cast<int>(i) / layout.cols;
        const float ix = layout.startX + static_cast<float>(col) * layout.stepX;
        const float iy = layout.startY + static_cast<float>(rowIdx) * layout.stepY - scrollY_;
        if (iy < 152.0f || (iy + layout.itemH) > 844.0f) continue;

        const Rect row{ix, iy, layout.itemW, layout.itemH};
        const bool sel = (static_cast<int>(i) == selectedLabIdx_);
        const bool hov = row.Contains(input.mouseX, input.mouseY);
        const auto& st = labStages_[i];
        if (sprites_) {
            DrawSpr("spr_stage_item", 0, ix, iy, sc, sc, 0.0f,
                                 sel ? ColorRGBA{1.0f, 0.95f, 0.78f, 1.0f}
                                     : (hov ? ColorRGBA{0.94f, 0.97f, 1.0f, 1.0f} : ColorRGBA{0.82f, 0.86f, 0.92f, 1.0f}),
                                 -325.0f);
            if (!st.parsedCfg.mapSprite.empty()) {
                const float px = ix + 9.0f * sc;
                const float py = iy + 35.0f * sc;
                const float pw = 68.0f * sc;
                const float ph = 68.0f * sc;
                DrawSprStretched(st.parsedCfg.mapSprite, 0, px, py, pw, ph,
                                              ColorRGBA::White(), -326.0f,
                                              ShaderMode::ClipRRect, px, py, pw, ph, 6.0f * sc);
            }
        } else {
            DrawRoundedPanel(row, sel ? 0x4A3A1CEEu : 0x223044E6u, 12.0f, -325.0f);
        }
        if (text_) {
            const double titleFont = std::clamp(12.5 * static_cast<double>(sc), 15.0, 20.0);
            DrawTxtAligned(st.title, ix + 16.0f * sc, iy + 18.0f * sc, titleFont,
                                   sel ? 0xFF7A3608u : 0xFF173A5Eu, (285.0f - 28.0f) * sc,
                                   TextStyleSpec::CleanInk(false, 700), 0.0f, 0.5f, -328.0f);
            DrawTxtAligned(st.subtitle, ix + 86.0f * sc, iy + 42.0f * sc, 13.0,
                                   0xFFEAF4FFu, (285.0f - 98.0f) * sc,
                                   TextStyleSpec::Body(false), 0.0f, 0.0f, -328.0f);
        }
    }
    if (maxScroll > 1.0f) {
        DrawScrollbar(992.0f, 174.0f, 636.0f, scrollY_, maxScroll, -330.0f);
    }

    // Bottom original function icons.
    if (sprites_) {
        const bool createHov = Rect{235.0f, 870.0f, 160.0f, 110.0f}.Contains(input.mouseX, input.mouseY);
        const bool playHov = Rect{1105.0f, 840.0f, 150.0f, 130.0f}.Contains(input.mouseX, input.mouseY);
        const bool mineHov = Rect{1295.0f, 840.0f, 150.0f, 130.0f}.Contains(input.mouseX, input.mouseY);
        const bool searchHov = Rect{1485.0f, 840.0f, 150.0f, 130.0f}.Contains(input.mouseX, input.mouseY);
        DrawSpr("spr_create_room", 0, 300.0f, 924.0f, 1.0f, 1.0f, 0.0f,
                             createHov ? ColorRGBA{1.0f, 0.95f, 0.78f, 1.0f} : ColorRGBA::White(), -326.0f);
        DrawSpr("spr_doctor_shop", 0, 1175.0f, 902.0f, 0.9f, 0.9f, 0.0f,
                             playHov ? ColorRGBA{1.0f, 0.95f, 0.78f, 1.0f} : ColorRGBA::White(), -326.0f);
        DrawSpr("spr_my_stages", 0, 1365.0f, 902.0f, 0.9f, 0.9f, 0.0f,
                             mineHov ? ColorRGBA{1.0f, 0.95f, 0.78f, 1.0f} : ColorRGBA::White(), -326.0f);
        DrawSpr("spr_search_team", 0, 1555.0f, 902.0f, 0.9f, 0.9f, 0.0f,
                             searchHov ? ColorRGBA{1.0f, 0.95f, 0.78f, 1.0f} : ColorRGBA::White(), -326.0f);
    }

    // Right preview detail uses original spr_stage_detail, origin (0,0), fully inside y <= 752.
    if (!labStages_.empty()) {
        const auto& st = labStages_[static_cast<size_t>(std::clamp(selectedLabIdx_, 0, static_cast<int>(labStages_.size()) - 1))];
        const float dx = kLabDetailX;
        const float dy = kLabDetailY;
        const float dsc = kLabDetailScale;
        if (sprites_) {
            DrawSpr("spr_stage_detail", 0, dx, dy, dsc, dsc, 0.0f,
                                 ColorRGBA::White(), -324.0f);
            if (!st.parsedCfg.mapSprite.empty()) {
                const float mpx = dx + 24.0f * dsc;
                const float mpy = dy + 58.0f * dsc;
                const float mpw = 345.0f * dsc;
                const float mph = 155.0f * dsc;
                DrawSprStretched(st.parsedCfg.mapSprite, 0, mpx, mpy, mpw, mph,
                                              ColorRGBA::White(), -327.0f,
                                              ShaderMode::ClipRRect, mpx, mpy, mpw, mph, 10.0f);
            }
        }
        if (text_) {
            DrawTxtStyled(st.parsedCfg.levelName.empty() ? st.title : st.parsedCfg.levelName,
                                  dx + 40.0f, dy + 294.0f, 21.0,
                                  0xFFFFE484u, 440.0, TextStyleSpec::Title(false), -328.0f);
            const char* envStr =
                st.parsedCfg.timeFeature == LevelTimeFeature::Sandstorm ? "沙漠风暴"
                : st.parsedCfg.timeFeature == LevelTimeFeature::Fog ? "火山浓雾"
                : st.parsedCfg.timeFeature == LevelTimeFeature::Night ? "黑夜战场" : "晴朗白昼";
            char meta[320];
            if (!st.author.empty()) {
                std::snprintf(meta, sizeof(meta),
                              "战场：%d × %d   初始火苗：%d   波次：%d（%s）\n"
                              "关卡作者：%s",
                              st.parsedCfg.mapCols, st.parsedCfg.mapRows, st.parsedCfg.startingFlame,
                              st.parsedCfg.totalWaves, envStr, st.author.c_str());
            } else {
                std::snprintf(meta, sizeof(meta),
                              "战场：%d × %d   初始火苗：%d\n"
                              "波次：%d（精英 %d · BOSS %d）   环境：%s",
                              st.parsedCfg.mapCols, st.parsedCfg.mapRows, st.parsedCfg.startingFlame,
                              st.parsedCfg.totalWaves, st.parsedCfg.eliteWave, st.parsedCfg.bossWave, envStr);
            }
            DrawTxtStyled(meta, dx + 40.0f, dy + 326.0f, 15.0, 0xFFE6EEF8u, 440.0,
                                  TextStyleSpec::Body(false), -328.0f);
            const std::string& descLine = !st.description.empty() ? st.description : st.subtitle;
            if (!descLine.empty()) {
                DrawTxtAligned(descLine, dx + 40.0f, dy + 382.0f, 14.5, 0xFFCFE0F5u, 440.0,
                                       TextStyleSpec::Body(false), 0.0f, 0.0f, -328.0f);
            }
            DrawTxtStyled("立即试玩", dx + 393.0f * dsc * 0.5f, dy + 378.0f * dsc, 21.0,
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

    auto commitUiAnimLevel = [&](int lvl) {
        const int clamped = std::clamp(lvl, 0, 2);
        progression_->SetConfigInt(*saveData_, "cfg_ui_anim", clamped);
        progression_->SetConfigInt(*saveData_, "cfg_anim_level", clamped);
        if (clamped == 0) {
            const float pillXs[3] = {753.0f, 879.0f, 1005.0f};
            uiAnimKnobX_ = pillXs[0];
            uiAnimKnobVel_ = 0.0f;
            uiAnimKnobSpd_ = 0.0f;
            tabAnimTick_ = -1;
            diffAnimTick_ = -1;
            editAttireAnimTick_ = -1;
            configVolIntroTick_ = -1;
        }
        NotifySaveChanged();
        NotifyConfigChanged();
    };

    if (configAnimDrag_) {
        if (input.leftHeld) {
            const float prevX = uiAnimKnobX_;
            if (std::fabs(input.mouseX - configAnimPressX_) > 6.0f) {
                configAnimDragMoved_ = true;
            }
            if (configAnimDragMoved_) {
                uiAnimKnobX_ = std::clamp(input.mouseX, 753.0f, 1005.0f);
                const float instSpd = std::clamp(std::fabs(uiAnimKnobX_ - prevX) / 20.0f, 0.0f, 1.0f);
                uiAnimKnobSpd_ = uiAnimKnobSpd_ * 0.65f + instSpd * 0.35f;
                const int liveLvl = std::clamp(static_cast<int>(std::lround((uiAnimKnobX_ - 753.0f) / 126.0f)), 0, 2);
                if (liveLvl != GetUiAnimLevel()) {
                    commitUiAnimLevel(liveLvl);
                    PlayClick(0.65f);
                }
            }
            return;
        }
        configAnimDrag_ = false;
        if (configAnimDragMoved_) {
            const int finalLvl = std::clamp(static_cast<int>(std::lround((uiAnimKnobX_ - 753.0f) / 126.0f)), 0, 2);
            commitUiAnimLevel(finalLvl);
        }
        configAnimDragMoved_ = false;
        return;
    }

    if (configTab_ == 1 && waitingKeybindIdx_ < 0 && std::abs(input.wheelDeltaY) > 0.1f) {
        configKeybindPage_ = std::clamp(configKeybindPage_ + (input.wheelDeltaY < 0.0f ? 1 : -1), 0, 2);
    }

    if (!input.leftPressed) return;

    if (HitCloseButton(1430.0f, 210.0f, input)) {
        PlayClick(0.75f);
        RequestClose();
        return;
    }

    // 4 original top tabs.
    const float tabXs[4] = {600.0f, 840.0f, 1080.0f, 1320.0f};
    for (int i = 0; i < 4; ++i) {
        if (Rect{tabXs[i] - 119.0f, 248.0f, 238.0f, 94.0f}.Contains(input.mouseX, input.mouseY)) {
            if (configTab_ != i) {
                TriggerTabSwitchAnim(configTab_, i);
                configTab_ = i;
                configAudioDrag_ = 0;
                configAnimDrag_ = false;
                waitingKeybindIdx_ = -1;
                if (i == 0 && GetUiAnimLevel() >= 2) {
                    configVolIntroTick_ = 0;
                }
                if (i == 2) {
                    const float pillXs[3] = {753.0f, 879.0f, 1005.0f};
                    uiAnimKnobX_ = pillXs[std::clamp(GetUiAnimLevel(), 0, 2)];
                    uiAnimKnobVel_ = 0.0f;
                    uiAnimKnobSpd_ = 0.0f;
                }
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
                configVolIntroTick_ = -1;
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
        configKeybindPage_ = std::clamp(configKeybindPage_, 0, 2);
        if (Rect{688.0f, 338.0f, 64.0f, 64.0f}.Contains(input.mouseX, input.mouseY)) {
            waitingKeybindIdx_ = -1;
            const bool next = !progression_->GetConfigFlag(*saveData_, "cfg_replace_place", false);
            progression_->SetConfigFlag(*saveData_, "cfg_replace_place", next);
            NotifySaveChanged();
            NotifyConfigChanged();
            PlayClick();
            return;
        }
        if (Rect{1128.0f, 338.0f, 64.0f, 64.0f}.Contains(input.mouseX, input.mouseY)) {
            waitingKeybindIdx_ = -1;
            const bool next = !progression_->GetConfigFlag(*saveData_, "cfg_quick_place", false);
            progression_->SetConfigFlag(*saveData_, "cfg_quick_place", next);
            NotifySaveChanged();
            NotifyConfigChanged();
            PlayClick();
            return;
        }

        // Paginated 2x4 keybind buttons (22 total: Shovel + Card Slots 1..21 across 3 pages)
        const int pageBase = configKeybindPage_ * 8;
        for (int i = 0; i < 8; ++i) {
            const int bindIdx = pageBase + i;
            if (bindIdx >= kTotalKeybindEntries) break;
            const int col = i % 2;
            const int row = i / 2;
            const float btnCx = (col == 0) ? 810.0f : 1235.0f;
            const float btnCy = 478.0f + static_cast<float>(row) * 72.0f;
            if (Rect{btnCx - 74.0f, btnCy - 26.0f, 148.0f, 52.0f}.Contains(input.mouseX, input.mouseY)) {
                waitingKeybindIdx_ = (waitingKeybindIdx_ == bindIdx) ? -1 : bindIdx;
                PlayClick();
                return;
            }
        }

        // Pagination arrows & Reset Default button
        if (Rect{800.0f, 774.0f, 64.0f, 64.0f}.Contains(input.mouseX, input.mouseY)) {
            waitingKeybindIdx_ = -1;
            configKeybindPage_ = (configKeybindPage_ + 2) % 3;
            PlayClick();
            return;
        }
        if (Rect{1056.0f, 774.0f, 64.0f, 64.0f}.Contains(input.mouseX, input.mouseY)) {
            waitingKeybindIdx_ = -1;
            configKeybindPage_ = (configKeybindPage_ + 1) % 3;
            PlayClick();
            return;
        }
        if (Rect{1210.0f, 778.0f, 152.0f, 56.0f}.Contains(input.mouseX, input.mouseY)) {
            waitingKeybindIdx_ = -1;
            for (int k = 0; k < kTotalKeybindEntries; ++k) {
                progression_->SetConfigInt(*saveData_, kKeybindSpecs[k].cfgKey, kKeybindSpecs[k].defaultCode);
            }
            NotifySaveChanged();
            NotifyConfigChanged();
            PlayClick(0.90f);
            if (toastFn_) toastFn_("已恢复原版默认快捷键（铲子 Tab · 卡槽 1-0 / Q-Y / A-G）");
            return;
        }
        waitingKeybindIdx_ = -1;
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
                    const bool next = !progression_->GetConfigFlag(*saveData_, "cfg_tex_filter", true);
                    progression_->SetConfigFlag(*saveData_, "cfg_tex_filter", next);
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
        // Row 6: 3-tier UI motion slider ("关闭 / 基础 / 完全" -> cfg_ui_anim = 0 / 1 / 2)
        const Rect animR{684.0f, 840.0f, 390.0f, 60.0f};
        if (animR.Contains(input.mouseX, input.mouseY)) {
            const int lvl = std::clamp(static_cast<int>(std::lround((input.mouseX - 753.0f) / 126.0f)), 0, 2);
            configAnimDrag_ = true;
            configAnimDragMoved_ = false;
            configAnimPressX_ = input.mouseX;
            commitUiAnimLevel(lvl);
            PlayClick();
            return;
        }
        return;
    }

    if (configTab_ == 3) {
        // Independent Card HP bar (cfg_card_hp_bar) & Enemy HP bar (cfg_enemy_hp_bar) + Lose-Focus Pause
        if (Rect{760.0f - 34.0f, 400.0f - 34.0f, 68.0f, 68.0f}.Contains(input.mouseX, input.mouseY)) {
            const bool next = !progression_->GetConfigFlag(*saveData_, "cfg_card_hp_bar", false);
            progression_->SetConfigFlag(*saveData_, "cfg_card_hp_bar", next);
            saveData_->pcMeta.erase("cfg_hp_bar_mode");
            saveData_->materials.erase("cfg_hp_bar_mode");
            NotifySaveChanged();
            NotifyConfigChanged();
            PlayClick();
            return;
        }
        if (Rect{760.0f - 34.0f, 500.0f - 34.0f, 68.0f, 68.0f}.Contains(input.mouseX, input.mouseY)) {
            const bool next = !progression_->GetConfigFlag(*saveData_, "cfg_enemy_hp_bar", false);
            progression_->SetConfigFlag(*saveData_, "cfg_enemy_hp_bar", next);
            saveData_->pcMeta.erase("cfg_hp_bar_mode");
            saveData_->materials.erase("cfg_hp_bar_mode");
            NotifySaveChanged();
            NotifyConfigChanged();
            PlayClick();
            return;
        }
        if (Rect{1180.0f - 34.0f, 450.0f - 34.0f, 68.0f, 68.0f}.Contains(input.mouseX, input.mouseY)) {
            const bool next = !progression_->GetConfigFlag(*saveData_, "cfg_lose_focus_pause", true);
            progression_->SetConfigFlag(*saveData_, "cfg_lose_focus_pause", next);
            NotifySaveChanged();
            NotifyConfigChanged();
            PlayClick();
            return;
        }

        const int cur = progression_->GetGameDifficulty(*saveData_);
        if (Rect{728.0f, 610.0f, 64.0f, 80.0f}.Contains(input.mouseX, input.mouseY)) {
            const int next = (cur + 3) % 4;
            diffAnimFrom_ = cur;
            diffAnimDir_ = -1;
            diffAnimTick_ = (GetUiAnimLevel() >= 2) ? 0 : -1;
            progression_->SetGameDifficulty(*saveData_, next);
            NotifySaveChanged();
            NotifyConfigChanged();
            PlayClick();
            return;
        }
        if (Rect{1153.0f, 610.0f, 64.0f, 80.0f}.Contains(input.mouseX, input.mouseY)) {
            const int next = (cur + 1) % 4;
            diffAnimFrom_ = cur;
            diffAnimDir_ = 1;
            diffAnimTick_ = (GetUiAnimLevel() >= 2) ? 0 : -1;
            progression_->SetGameDifficulty(*saveData_, next);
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
        DrawSpr("spr_option_menu_bg_1", 0, 960.0f, 540.0f, 1.0f, 1.0f, 0.0f,
                ColorRGBA::White(), -322.0f);
        DrawSpr("spr_option_menu_bg_2", 0, 960.0f, 615.0f, 1.0f, 1.0f, 0.0f,
                ColorRGBA::White(), -324.0f);
        const char* tabSprs[4] = {
            "spr_option_select_btn_1", "spr_option_select_btn_2",
            "spr_option_select_btn_3", "spr_option_select_btn_4",
        };
        const float tabXs[4] = {600.0f, 840.0f, 1080.0f, 1320.0f};
        for (int i = 0; i < 4; ++i) {
            DrawSpr(tabSprs[i], configTab_ == i ? 1 : 0, tabXs[i], 295.0f,
                    1.0f, 1.0f, 0.0f, ColorRGBA::White(), -326.0f);
        }
    } else {
        DrawRoundedPanel({430.0f, 153.0f, 1060.0f, 774.0f}, 0x261B12F5u, 24.0f, -322.0f);
    }

    BeginTabContentAnim();
    if (configTab_ == 0) {
        const float bgm = std::clamp(progression_->GetConfigFloat(*saveData_, "cfg_bgm_vol", 0.85f), 0.0f, 1.0f);
        const float sfx = std::clamp(progression_->GetConfigFloat(*saveData_, "cfg_sfx_vol", 0.85f), 0.0f, 1.0f);
        const bool muted = progression_->GetConfigFlag(*saveData_, "cfg_muted", false);
        float introEase = 1.0f;
        if (configVolIntroTick_ >= 0 && GetUiAnimLevel() >= 2) {
            introEase = EaseOutCubicPanel(static_cast<float>(configVolIntroTick_) /
                                          static_cast<float>(kVolIntroFrames));
        }
        const float vols[2] = {bgm * introEase, sfx * introEase};
        const float sliderYs[2] = {405.0f, 503.0f};
        if (sprites_) {
            DrawSpr("spr_option_volume_bg", 0, 960.0f, 453.0f, 1.0f, 1.0f, 0.0f,
                    ColorRGBA::White(), -328.0f);
        }
        for (int ch = 0; ch < 2; ++ch) {
            const float sy = sliderYs[ch];
            const float sx = 680.0f + 560.0f * vols[ch];
            if (sprites_) {
                DrawSpr("spr_option_volume_bar", 0, 960.0f, sy, 1.0f, 1.0f, 0.0f,
                        ColorRGBA::White(), -329.0f);
                DrawSpr("spr_option_volume_slider", 0, sx, sy, 1.0f, 1.0f, 0.0f,
                        ColorRGBA::White(), -330.0f);
                const float rawV = (ch == 0) ? bgm : sfx;
                DrawSpr("spr_option_mute_btn", rawV <= 0.001f ? 1 : 0, 1292.0f, sy + 3.0f,
                        1.0f, 1.0f, 0.0f, ColorRGBA::White(), -330.0f);
            }
            if (text_) {
                char pct[32];
                std::snprintf(pct, sizeof(pct), "%d%%", static_cast<int>(std::lround(vols[ch] * 100.0f)));
                DrawTxtStyled(pct, 1195.0f, sy - 42.0f, 21.0, 0xFF9DCFECu, 140.0,
                              TextStyleSpec::HudDigit(true), -331.0f, true, true);
                DrawTxtStyled(ch == 0 ? "背景音乐" : "音效", 790.0f, sy - 42.0f, 22.0,
                              0xFF9DCFECu, 220.0, TextStyleSpec::Button(false), -331.0f);
            }
        }
        DrawOptionToggle(940.0f, 640.0f, muted, input, -329.0f);
        if (text_) {
            DrawTxtStyled("全局静音", 1000.0f, 640.0f, 22.0, 0xFFF5EFE2u, 220.0,
                          TextStyleSpec::Button(false), -331.0f);
        }
    } else if (configTab_ == 1) {
        const bool replaceOn = progression_->GetConfigFlag(*saveData_, "cfg_replace_place", false);
        const bool quickOn = progression_->GetConfigFlag(*saveData_, "cfg_quick_place", false);
        configKeybindPage_ = std::clamp(configKeybindPage_, 0, 2);
        DrawOptionToggle(720.0f, 370.0f, replaceOn, input, -329.0f);
        DrawOptionToggle(1160.0f, 370.0f, quickOn, input, -329.0f);
        if (text_) {
            DrawTxtStyled("替换放置", 620.0f, 370.0f, 23.0, 0xFF9DCFECu, 180.0,
                          TextStyleSpec::Button(true), -330.0f, true, true);
            DrawTxtStyled("快速放置", 1060.0f, 370.0f, 23.0, 0xFF9DCFECu, 180.0,
                          TextStyleSpec::Button(true), -330.0f, true, true);
            DrawTxtStyled("点击按键框自定义改键（按 ESC 取消） · 替换放置自动移除同层旧卡 · 快速放置按键直放",
                          960.0f, 422.0f, 16.5, 0xFFDAD0C0u, 820.0,
                          TextStyleSpec::Body(true), -330.0f, true, true);
        }

        const int pageBase = configKeybindPage_ * 8;
        for (int i = 0; i < 8; ++i) {
            const int bindIdx = pageBase + i;
            if (bindIdx >= kTotalKeybindEntries) break;
            const int col = i % 2;
            const int row = i / 2;
            const float labelX = (col == 0) ? 650.0f : 1075.0f;
            const float btnCx = (col == 0) ? 810.0f : 1235.0f;
            const float btnCy = 478.0f + static_cast<float>(row) * 72.0f;
            const auto& spec = kKeybindSpecs[bindIdx];
            const bool isWaiting = (waitingKeybindIdx_ == bindIdx);
            const bool hov = Rect{btnCx - 74.0f, btnCy - 26.0f, 148.0f, 52.0f}
                                 .Contains(input.mouseX, input.mouseY);
            const int32_t boundCode = progression_->GetConfigInt(*saveData_, spec.cfgKey, spec.defaultCode);
            const std::string keyText = isWaiting ? "请按键..." : KeyCodeToLabel(boundCode);

            if (text_) {
                DrawTxtStyled(spec.displayName, labelX, btnCy, 20.5, 0xFFF5EFE2u, 150.0,
                              TextStyleSpec::Button(true), -330.0f, true, true);
            }
            DrawRoundedPanel({btnCx - 72.0f, btnCy - 23.0f, 144.0f, 46.0f},
                             isWaiting ? 0xD9881EFFu : (hov ? 0x3E5778F0u : 0x223248E8u),
                             11.0f, -329.0f);
            if (text_) {
                DrawTxtStyled(keyText, btnCx, btnCy, 19.5,
                              isWaiting ? 0xFFFFF8DCu : 0xFFFFE382u, 132.0,
                              TextStyleSpec::HudDigit(true), -331.0f, true, true);
            }
        }

        if (sprites_) {
            DrawSpr("spr_tower_cake_page_btn", 0, 832.0f, 806.0f, 0.85f, 0.85f, 0.0f,
                    ColorRGBA::White(), -330.0f);
            DrawSpr("spr_tower_cake_page_btn", 1, 1088.0f, 806.0f, -0.85f, 0.85f, 0.0f,
                    ColorRGBA::White(), -330.0f);
        }
        if (text_) {
            char pgBuf[32];
            std::snprintf(pgBuf, sizeof(pgBuf), "快捷键 %d / 3", configKeybindPage_ + 1);
            DrawTxtStyled(pgBuf, 960.0f, 806.0f, 19.5, 0xFFFFE382u, 180.0,
                          TextStyleSpec::HudDigit(true), -331.0f, true, true);
        }
        const bool resetHov = Rect{1210.0f, 778.0f, 152.0f, 56.0f}.Contains(input.mouseX, input.mouseY);
        DrawCommonButton(1286.0f, 806.0f, 0.78f, "恢复默认", resetHov, false, -330.0f, 17.5);
    } else if (configTab_ == 2) {
        const bool shake = progression_->GetConfigFlag(*saveData_, "cfg_screen_shake", true);
        const bool flash = progression_->GetConfigFlag(*saveData_, "cfg_screen_flash", true);
        const bool texFilter = progression_->GetConfigFlag(*saveData_, "cfg_tex_filter", true);
        const bool pauseDim = progression_->GetConfigFlag(*saveData_, "cfg_pause_dim", true);
        const bool showPerf = progression_->GetConfigFlag(*saveData_, "cfg_show_perf", false);
        const bool highFps = progression_->IsHighFpsInterpEnabled(*saveData_);
        const int animLvl = GetUiAnimLevel();
        DrawOptionToggle(720.0f, 350.0f, shake, input, -329.0f);
        DrawOptionToggle(1160.0f, 350.0f, flash, input, -329.0f);
        DrawOptionToggle(720.0f, 450.0f, texFilter, input, -329.0f);
        DrawOptionToggle(1160.0f, 450.0f, pauseDim, input, -329.0f);
        DrawOptionToggle(720.0f, 550.0f, showPerf, input, -329.0f);
        DrawOptionToggle(1160.0f, 550.0f, highFps, input, -329.0f);
        if (text_) {
            DrawTxtStyled("屏幕震动", 620.0f, 350.0f, 22.0, 0xFFF5EFE2u, 160.0,
                          TextStyleSpec::Button(true), -330.0f, true, true);
            DrawTxtStyled("闪烁效果", 1060.0f, 350.0f, 22.0, 0xFFF5EFE2u, 160.0,
                          TextStyleSpec::Button(true), -330.0f, true, true);
            DrawTxtStyled("纹理过滤", 620.0f, 450.0f, 22.0, 0xFFF5EFE2u, 170.0,
                          TextStyleSpec::Button(true), -330.0f, true, true);
            DrawTxtStyled("暂停暗色滤镜", 1060.0f, 450.0f, 22.0, 0xFFF5EFE2u, 170.0,
                          TextStyleSpec::Button(true), -330.0f, true, true);
            DrawTxtStyled("性能 HUD 显示", 620.0f, 550.0f, 22.0, 0xFFF5EFE2u, 170.0,
                          TextStyleSpec::Button(true), -330.0f, true, true);
            DrawTxtStyled("120Hz 平滑插帧", 1050.0f, 550.0f, 20.5, 0xFFF5EFE2u, 180.0,
                          TextStyleSpec::Button(true), -330.0f, true, true);
        }
        if (sprites_) {
            const float knobX = std::clamp(uiAnimKnobX_, 753.0f, 1005.0f);
            const float spd = (animLvl > 0) ? std::clamp(uiAnimKnobSpd_, 0.0f, 1.0f) : 0.0f;
            const float pillSx = 1.0f + 0.10f * spd;
            const float pillSy = 1.0f - 0.13f * spd;
            DrawSpr("spr_option_anim_label", 0, 600.0f, 870.0f, 1.0f, 1.0f, 0.0f,
                    ColorRGBA::White(), -329.0f);
            DrawSpr("spr_option_anim_track", 0, 879.0f, 870.0f, 1.0f, 1.0f, 0.0f,
                    ColorRGBA::White(), -329.0f);
            DrawSpr("spr_option_anim_pill", 0, knobX, 870.0f, pillSx, pillSy,
                    0.0f, ColorRGBA::White(), -330.0f);
        } else {
            DrawRoundedPanel({690.0f, 848.0f, 378.0f, 44.0f}, 0x1E2D44E6u, 22.0f, -329.0f);
            const float knobX = std::clamp(uiAnimKnobX_, 753.0f, 1005.0f);
            DrawRoundedPanel({knobX - 60.0f, 853.0f, 120.0f, 34.0f}, 0xFFF2D6F5u, 17.0f, -330.0f);
        }
        if (text_) {
            if (!sprites_) {
                DrawTxtStyled("动效分级", 600.0f, 870.0f, 21.0, 0xFFF5EFE2u, 150.0,
                              TextStyleSpec::Button(true), -330.0f, true, true);
            }
            const char* animNames[3] = {"关闭", "基础", "完全"};
            const float pillXs[3] = {753.0f, 879.0f, 1005.0f};
            for (int a = 0; a < 3; ++a) {
                if (a == animLvl) {
                    DrawTxtStyled(animNames[a], pillXs[a], 870.0f, 19.0,
                                  0xFF4A341Au, 90.0,
                                  TextStyleSpec::CleanInk(true, 700), -331.0f, true, true);
                } else {
                    DrawTxtStyled(animNames[a], pillXs[a], 870.0f, 19.0,
                                  0xFFFFFFFFu, 90.0,
                                  TextStyleSpec::Button(true), -331.0f, true, true);
                }
            }
        }
    } else {
        // Tab 3: Game Settings — split Card HP Bar & Enemy HP Bar + Lose-Focus Pause + 4-Tier Difficulty
        const bool cardHp = progression_->GetConfigFlag(*saveData_, "cfg_card_hp_bar", false);
        const bool enemyHp = progression_->GetConfigFlag(*saveData_, "cfg_enemy_hp_bar", false);
        const bool focusPause = progression_->GetConfigFlag(*saveData_, "cfg_lose_focus_pause", true);
        DrawOptionToggle(760.0f, 400.0f, cardHp, input, -329.0f);
        DrawOptionToggle(760.0f, 500.0f, enemyHp, input, -329.0f);
        DrawOptionToggle(1180.0f, 450.0f, focusPause, input, -329.0f);
        if (text_) {
            DrawTxtStyled("卡片血条", 620.0f, 400.0f, 22.0, 0xFFF5EFE2u, 170.0,
                          TextStyleSpec::Button(true), -330.0f, true, true);
            DrawTxtStyled("敌人血条", 620.0f, 500.0f, 22.0, 0xFFF5EFE2u, 170.0,
                          TextStyleSpec::Button(true), -330.0f, true, true);
            DrawTxtStyled("失焦自动暂停", 1040.0f, 450.0f, 21.0, 0xFFF5EFE2u, 190.0,
                          TextStyleSpec::Button(true), -330.0f, true, true);
        }

        const int difficulty = std::clamp(progression_->GetGameDifficulty(*saveData_), 0, 3);
        if (sprites_) {
            const int fromDiff = std::clamp(diffAnimFrom_, 0, 3);
            if (diffAnimTick_ >= 0 && GetUiAnimLevel() >= 2 && fromDiff != difficulty) {
                // Upstream obj_config_menu/Draw_0.gml:126-153: spr_option_menu_difficulty (1224*0.2 = 244.8) + 2*14 pad = 272.8px
                constexpr float kWinW = 272.8f;
                constexpr float kClipL = 975.0f - kWinW * 0.5f;
                constexpr float kClipR = 975.0f + kWinW * 0.5f;
                const float p = static_cast<float>(diffAnimTick_) / static_cast<float>(kDiffSlideFrames);
                const float e = EaseOutCubicPanel(p);
                const float shift = kWinW * e;
                const float dxOld = -static_cast<float>(diffAnimDir_) * shift;
                const float dxNew = static_cast<float>(diffAnimDir_) * (kWinW - shift);
                DrawSprClippedH("spr_option_menu_difficulty", fromDiff,
                                975.0f + dxOld, 642.0f, 0.2f, 0.2f, ColorRGBA::White(), -329.0f,
                                kClipL, kClipR);
                DrawSprClippedH("spr_option_menu_difficulty", difficulty,
                                975.0f + dxNew, 642.0f, 0.2f, 0.2f, ColorRGBA::White(), -329.0f,
                                kClipL, kClipR);
            } else {
                DrawSpr("spr_option_menu_difficulty", difficulty, 975.0f, 642.0f, 0.2f, 0.2f,
                        0.0f, ColorRGBA::White(), -329.0f);
            }
            DrawSpr("spr_tower_cake_page_btn", 0, 760.0f, 650.0f, 0.9f, 0.9f, 0.0f,
                    ColorRGBA::White(), -330.0f);
            DrawSpr("spr_tower_cake_page_btn", 1, 1185.0f, 650.0f, -0.9f, 0.9f, 0.0f,
                    ColorRGBA::White(), -330.0f);
        }
        if (text_) {
            const char* desc = difficulty == 0 ? "初始火苗增加 150，敌人血量降低 20%"
                             : difficulty == 1 ? "标准的游戏体验（普通默认难度）"
                             : difficulty == 2 ? "重新设计的高难关卡配置，挑战更强鼠潮"
                             : "在浮空级基础上，所有敌人血量增加 20%，非魔塔最大出怪间隔减半";
            DrawTxtStyled(desc, 975.0f, 742.0f, 20.0, 0xFFE8E0D2u, 680.0,
                          TextStyleSpec::Body(true), -331.0f, true, true);
        }
    }
    EndTabContentAnim();

    DrawCloseButton(1430.0f, 210.0f, -335.0f, input);
}

void TownPanelsUI::TickEditMenu(const InputState& input) {
    if (!saveData_ || !progression_) return;
    if (!input.leftPressed) return;

    const int activeSlot = std::clamp(getActiveSaveSlotFn_ ? getActiveSaveSlotFn_() : 1, 1, 5);

    if (editResetConfirmOpen_) {
        const Rect okR{872.0f - 62.0f, 614.0f - 26.0f, 124.0f, 52.0f};
        const Rect cancelR{1048.0f - 62.0f, 614.0f - 26.0f, 124.0f, 52.0f};
        if (okR.Contains(input.mouseX, input.mouseY)) {
            editResetConfirmOpen_ = false;
            PlayClick(0.90f);
            if (resetSaveSlotFn_) {
                resetSaveSlotFn_();
            }
            editPendingName_ = progression_->GetPlayerName(*saveData_);
            editPendingAttireId_ = progression_->GetEquippedPlayerAttire(*saveData_);
            editAttireIdx_ = 0;
            editAttireFromIdx_ = 0;
            editAttireAnimTick_ = -1;
            editAttireCount_ = 1;
            if (toastFn_) {
                toastFn_("已清空存档槽 " + std::to_string(activeSlot) + "（恢复为 Lv.1 初始状态）");
            }
            return;
        }
        if (cancelR.Contains(input.mouseX, input.mouseY) ||
            !Rect{715.0f, 391.0f, 490.0f, 297.0f}.Contains(input.mouseX, input.mouseY)) {
            editResetConfirmOpen_ = false;
            PlayClick(0.75f);
            return;
        }
        return;
    }

    // Close X discards uncommitted staging edits (obj_edit_menu Cancel parity)
    if (HitCloseButton(1430.0f, 210.0f, input)) {
        PlayClick(0.75f);
        RequestClose();
        return;
    }

    // 5 original save slot buttons (1..5 -> save0..save4.json; switches slot and returns to Delicious Town).
    for (int i = 0; i < 5; ++i) {
        const float cx = 760.0f + static_cast<float>(i) * 140.0f;
        if (Rect{cx - 66.0f, 417.0f, 132.0f, 70.0f}.Contains(input.mouseX, input.mouseY)) {
            const int slot1to5 = i + 1;
            PlayClick();
            if (slot1to5 != activeSlot) {
                if (switchSaveSlotFn_) switchSaveSlotFn_(slot1to5);
                editPendingName_ = progression_->GetPlayerName(*saveData_);
                editPendingAttireId_ = progression_->GetEquippedPlayerAttire(*saveData_);
                const auto slotAttires = OwnedPlayerAttireCandidates();
                editAttireCount_ = std::max(1, static_cast<int>(slotAttires.size()));
                editAttireIdx_ = 0;
                for (int k = 0; k < static_cast<int>(slotAttires.size()); ++k) {
                    if (slotAttires[static_cast<size_t>(k)] == editPendingAttireId_) {
                        editAttireIdx_ = k;
                        break;
                    }
                }
                editAttireFromIdx_ = editAttireIdx_;
                editAttireAnimTick_ = -1;
                if (toastFn_) toastFn_("已切换到存档槽 " + std::to_string(slot1to5));
            }
            return;
        }
    }

    // Player name preset cycle (staged in editPendingName_, committed only on "保存"!).
    if (Rect{680.0f, 310.0f, 520.0f, 76.0f}.Contains(input.mouseX, input.mouseY)) {
        static const char* const kNames[] = {
            "Player", "Spring曙光", "美味冒险家", "鼠军克星", "美食猎人", "FVM-Reborn"
        };
        const int count = static_cast<int>(sizeof(kNames) / sizeof(kNames[0]));
        int curIdx = -1;
        for (int i = 0; i < count; ++i) {
            if (editPendingName_ == kNames[i]) {
                curIdx = i;
                break;
            }
        }
        const int next = (curIdx + 1) % count;
        editPendingName_ = kNames[next];
        PlayClick();
        if (toastFn_) toastFn_(std::string("预览角色名：") + editPendingName_ + "（点击保存生效）");
        return;
    }

    // Player attire switch arrows (staged in editPendingAttireId_ + 18-frame cropped slide!).
    const auto attires = OwnedPlayerAttireCandidates();
    const int n = std::max(1, static_cast<int>(attires.size()));
    editAttireCount_ = n;
    editAttireIdx_ = ((editAttireIdx_ % n) + n) % n;
    auto switchAttire = [&](int delta) {
        if (n <= 1) {
            editAttireFromIdx_ = editAttireIdx_;
            editAttireAnimTick_ = -1;
            PlayClick(0.65f);
            if (toastFn_) toastFn_("当前存档暂无已解锁的角色时装");
            return;
        }
        editAttireFromIdx_ = editAttireIdx_;
        editAttireIdx_ = (editAttireIdx_ + delta + n) % n;
        editPendingAttireId_ = attires.empty() ? "" : attires[static_cast<size_t>(editAttireIdx_)];
        editAttireAnimDir_ = (delta >= 0) ? 1 : -1;
        editAttireAnimTick_ = (GetUiAnimLevel() >= 2 && editAttireFromIdx_ != editAttireIdx_) ? 0 : -1;
        PlayClick();
    };
    if (Rect{708.0f, 592.0f, 64.0f, 76.0f}.Contains(input.mouseX, input.mouseY)) {
        switchAttire(-1);
        return;
    }
    if (Rect{1348.0f, 592.0f, 64.0f, 76.0f}.Contains(input.mouseX, input.mouseY)) {
        switchAttire(1);
        return;
    }

    // Bottom original spr_common_button function row: 保存 / 导入存档 / 导出备份 / 清空存档 / 全图鉴解锁 / 取消
    const float btnXs[6] = {575.0f, 729.0f, 883.0f, 1037.0f, 1191.0f, 1345.0f};
    for (int i = 0; i < 6; ++i) {
        if (!Rect{btnXs[i] - 62.0f, 788.0f, 124.0f, 64.0f}.Contains(input.mouseX, input.mouseY)) continue;
        if (i == 0) {
            if (!editPendingName_.empty()) {
                progression_->SetPlayerName(*saveData_, editPendingName_);
            }
            progression_->EquipPlayerAttire(*saveData_, editPendingAttireId_.empty() ? "none" : editPendingAttireId_);
            NotifySaveChanged();
            PlayClick(0.90f);
            if (toastFn_) toastFn_("角色信息与时装已保存");
            RequestClose();
        } else if (i == 1) {
            PlayClick();
            if (savePickerFn_) savePickerFn_("import");
            if (toastFn_) toastFn_("请选择要导入的存档 JSON 文件…");
        } else if (i == 2) {
            PlayClick();
            if (savePickerFn_) savePickerFn_("export");
            if (toastFn_) toastFn_("正在导出存档备份 JSON…");
        } else if (i == 3) {
            PlayClick(0.85f);
            editResetConfirmOpen_ = true;
        } else if (i == 4) {
            PlayClick(0.90f);
            if (unlockAllSandboxFn_) {
                unlockAllSandboxFn_();
            } else if (catalog_) {
                progression_->UnlockAllShowcase(*saveData_, *catalog_);
            }
            editPendingName_ = progression_->GetPlayerName(*saveData_);
            editPendingAttireId_ = progression_->GetEquippedPlayerAttire(*saveData_);
            const auto unlockedAttires = OwnedPlayerAttireCandidates();
            editAttireCount_ = std::max(1, static_cast<int>(unlockedAttires.size()));
            editAttireIdx_ = 0;
            for (int k = 0; k < static_cast<int>(unlockedAttires.size()); ++k) {
                if (unlockedAttires[static_cast<size_t>(k)] == editPendingAttireId_) {
                    editAttireIdx_ = k;
                    break;
                }
            }
            editAttireFromIdx_ = editAttireIdx_;
            editAttireAnimTick_ = -1;
            NotifySaveChanged();
            if (toastFn_) toastFn_("已执行全图鉴解锁");
        } else {
            // "取消": discard uncommitted staging name/attire changes!
            PlayClick(0.75f);
            RequestClose();
        }
        return;
    }
}

void TownPanelsUI::RenderEditMenu(const InputState& input, uint64_t appTick) {
    if (!saveData_ || !progression_) return;

    if (sprites_) {
        DrawSpr("spr_edit_menu_bg_1", 0, 960.0f, 540.0f, 1.0f, 1.0f, 0.0f,
                ColorRGBA::White(), -322.0f);
        DrawSpr("spr_edit_menu_bg_2", 0, 960.0f, 590.0f, 1.0f, 1.0f, 0.0f,
                ColorRGBA::White(), -324.0f);
    } else {
        DrawRoundedPanel({430.0f, 153.0f, 1060.0f, 774.0f}, 0x261B12F5u, 24.0f, -322.0f);
    }

    if (text_) {
        const std::string& playerName = editPendingName_.empty()
            ? progression_->GetPlayerName(*saveData_)
            : editPendingName_;
        constexpr float kPillLeft = 732.0f;
        constexpr float kPillRight = 1388.0f;
        constexpr float kPillCenterY = 357.5f;
        DrawTxtAligned(playerName, kPillLeft + 24.0f, kPillCenterY, 26.0,
                       0xFF2C1E10u, 380.0, TextStyleSpec::CleanInk(false, 700),
                       0.0f, 0.5f, -330.0f);
        DrawTxtAligned("点击切换称号（保存生效）", kPillRight - 20.0f, kPillCenterY, 15.0,
                       0xFF7A6852u, 210.0, TextStyleSpec::CleanInk(false, 600),
                       1.0f, 0.5f, -330.0f);
    }

    // 5 original save slot buttons (frame=2 pressed active slot + unmistakable gold active ring & badge).
    const int activeSlot = std::clamp(getActiveSaveSlotFn_ ? getActiveSaveSlotFn_() : 1, 1, 5);
    for (int i = 0; i < 5; ++i) {
        const float cx = 760.0f + static_cast<float>(i) * 140.0f;
        const bool isCurrent = (activeSlot == i + 1);
        const bool hov = Rect{cx - 66.0f, 417.0f, 132.0f, 70.0f}.Contains(input.mouseX, input.mouseY);
        const int frame = isCurrent ? 2 : (hov ? 1 : 0);
        if (isCurrent) {
            DrawRoundedPanel({cx - 69.0f, 414.0f, 138.0f, 76.0f}, 0xFFD95EC0u, 15.0f, -328.5f);
        }
        if (sprites_) {
            DrawSpr("spr_save_slot_btn", frame, cx, 452.0f, 1.0f, 1.0f, 0.0f,
                    ColorRGBA::White(), -329.0f);
        }
        if (isCurrent) {
            DrawRoundedPanel({cx - 42.0f, 484.0f, 84.0f, 5.0f}, 0xFFFFE382u, 2.5f, -330.5f);
        }
        if (text_) {
            DrawTxtStyled(std::to_string(i + 1), cx, 450.0f, 24.0,
                          isCurrent ? 0xFFFFE382u : 0xFFFFFFFFu, 70.0,
                          TextStyleSpec::HudDigit(true), -331.0f, true, true);
            if (querySaveSlotSummaryFn_) {
                const std::string summary = querySaveSlotSummaryFn_(i + 1);
                if (!summary.empty()) {
                    const std::string disp = isCurrent ? ("● " + summary) : summary;
                    DrawTxtStyled(disp, cx, 505.0f, isCurrent ? 12.8 : 13.5,
                                  isCurrent ? 0xFFFFE382u : 0xFFDCD3C4u, 138.0,
                                  isCurrent ? TextStyleSpec::Button(true) : TextStyleSpec::Body(true),
                                  -331.0f, true, true);
                }
            }
        }
    }

    // Player attire preview + 18-frame horizontally clipped slide inside [786..1334] (sw_win_w = 548).
    // Single centered live animated protagonist + equipped main weapon (no duplicate cropped head icon!).
    const auto attires = OwnedPlayerAttireCandidates();
    const int n = std::max(1, static_cast<int>(attires.size()));
    const int idx = ((editAttireIdx_ % n) + n) % n;
    const int fromIdx = ((editAttireFromIdx_ % n) + n) % n;
    const int idleFrame = static_cast<int>((appTick / 6u) % 8u);
    const std::string eqMainId = progression_->GetEquippedWeaponInSlot(*saveData_, "main_weapon");
    const std::string weaponBattleSpr = eqMainId.empty() ? std::string() : ("spr_" + eqMainId);
    constexpr float kAttireClipL = 786.0f;
    constexpr float kAttireClipR = 1334.0f;
    constexpr float kAttireWinW = kAttireClipR - kAttireClipL; // 548px
    constexpr float kAttireCenterX = 1060.0f;
    auto drawAttireEntry = [&](int entryIdx, float dx, bool clipToWindow) {
        const int safeIdx = ((entryIdx % n) + n) % n;
        const std::string aid = attires.empty() ? "" : attires[static_cast<size_t>(safeIdx)];
        const AttireDef* ad = progression_->FindAttire(aid);
        std::string bodySpr = "spr_player_character";
        if (ad && !ad->sprites.empty() && !ad->sprites[0].empty()) {
            bodySpr = ad->sprites[0];
        }
        if (sprites_) {
            constexpr float kBodyScale = 1.28f; // 0.8 * 1.6f proportional preview inside 224px sw_win
            constexpr float kRatio = kBodyScale / 1.6f;
            const float wScale = ((eqMainId == "ice_gun") ? 1.8f : 1.6f) * kRatio;
            const float wOffY = ((eqMainId == "ice_gun") ? -110.0f : -100.0f) * kRatio;
            const float bodyX = kAttireCenterX + dx;
            const float bodyY = 688.0f;
            if (clipToWindow) {
                DrawSprClippedH(bodySpr, idleFrame, bodyX, bodyY, kBodyScale, kBodyScale,
                                ColorRGBA::White(), -329.0f, kAttireClipL, kAttireClipR);
                if (!weaponBattleSpr.empty() && sprites_->FindSprite(weaponBattleSpr) != nullptr) {
                    DrawSprClippedH(weaponBattleSpr, idleFrame, bodyX - 10.0f * kRatio, bodyY + wOffY,
                                    wScale, wScale, ColorRGBA::White(), -329.5f,
                                    kAttireClipL, kAttireClipR);
                }
            } else {
                DrawSpr(bodySpr, idleFrame, bodyX, bodyY, kBodyScale, kBodyScale, 0.0f,
                        ColorRGBA::White(), -329.0f);
                if (!weaponBattleSpr.empty() && sprites_->FindSprite(weaponBattleSpr) != nullptr) {
                    DrawSpr(weaponBattleSpr, idleFrame, bodyX - 10.0f * kRatio, bodyY + wOffY,
                            wScale, wScale, 0.0f, ColorRGBA::White(), -329.5f);
                }
            }
        }
        if (text_) {
            const float absDx = std::fabs(dx);
            // Keep 240px max-width label strictly within [786..1334]: 1060 ± 150 ± 120 = [790..1330].
            if (!clipToWindow || absDx < 150.0f) {
                const float fade = clipToWindow ? std::clamp(1.0f - absDx / 150.0f, 0.0f, 1.0f) : 1.0f;
                const float prevA = animAlpha_;
                animAlpha_ *= fade;
                DrawTxtStyled(ad ? ad->name : "无（默认形象）", kAttireCenterX + dx, 718.0f, 20.5,
                              0xFFF5EFE2u, 240.0, TextStyleSpec::Button(true), -330.0f, true, true);
                animAlpha_ = prevA;
            }
        }
    };
    if (editAttireAnimTick_ >= 0 && GetUiAnimLevel() >= 2 && n > 1 && fromIdx != idx) {
        const float p = static_cast<float>(editAttireAnimTick_) / static_cast<float>(kAttireSlideFrames);
        const float e = EaseOutCubicPanel(p);
        const float shift = kAttireWinW * e;
        drawAttireEntry(fromIdx, -static_cast<float>(editAttireAnimDir_) * shift, true);
        drawAttireEntry(idx, static_cast<float>(editAttireAnimDir_) * (kAttireWinW - shift), true);
    } else {
        drawAttireEntry(idx, 0.0f, false);
    }
    if (sprites_) {
        DrawSpr("spr_tower_cake_page_btn", 0, 740.0f, 630.0f, 0.9f, 0.9f, 0.0f,
                ColorRGBA::White(), -330.0f);
        DrawSpr("spr_tower_cake_page_btn", 1, 1380.0f, 630.0f, -0.9f, 0.9f, 0.0f,
                ColorRGBA::White(), -330.0f);
    }

    // Bottom original spr_common_button function row ("取消" discards staged changes).
    const float btnXs[6] = {575.0f, 729.0f, 883.0f, 1037.0f, 1191.0f, 1345.0f};
    const char* labels[6] = {"保存", "导入存档", "导出备份", "清空存档", "全图鉴解锁", "取消"};
    for (int i = 0; i < 6; ++i) {
        const bool hov = !editResetConfirmOpen_ &&
                         Rect{btnXs[i] - 62.0f, 788.0f, 124.0f, 64.0f}.Contains(input.mouseX, input.mouseY);
        DrawCommonButton(btnXs[i], 820.0f, 0.78f, labels[i], hov, false, -331.0f, 17.5);
    }

    DrawCloseButton(1430.0f, 210.0f, -335.0f, input);

    if (editResetConfirmOpen_) {
        DrawRoundedPanel({0.0f, 0.0f, kLogicalWidth, kLogicalHeight}, 0x000000B0u, 0.0f, -340.0f);
        if (sprites_) {
            DrawSpr("spr_battle_escape_menu", 0, 960.0f, 540.0f, 1.5f, 1.5f, 0.0f,
                    ColorRGBA::White(), -342.0f);
        } else {
            DrawRoundedPanel({715.0f, 391.0f, 490.0f, 297.0f}, 0x261B12F8u, 22.0f, -342.0f);
        }
        if (text_) {
            DrawTxtStyled("清空存档确认", 960.0f, 426.0f, 25.0, 0xFFFFFFFFu, 320.0,
                          TextStyleSpec::Title(true), -344.0f, true, true);
            const std::string msg = "确定清空存档槽 " + std::to_string(activeSlot) +
                                    " 的全部进度吗？\n将恢复为 Lv.1 初始状态，\n全局音量、难度与画面设置保留。";
            DrawTxtStyled(msg, 960.0f, 518.0f, 19.0, 0xFFFFF8ECu, 396.0,
                          TextStyleSpec::Button(true), -344.0f, true, true);
        }
        const bool okHov = Rect{872.0f - 62.0f, 614.0f - 26.0f, 124.0f, 52.0f}.Contains(input.mouseX, input.mouseY);
        const bool cancelHov = Rect{1048.0f - 62.0f, 614.0f - 26.0f, 124.0f, 52.0f}.Contains(input.mouseX, input.mouseY);
        DrawCommonButton(872.0f, 614.0f, 0.75f, "确定清空", okHov, false, -345.0f, 18.0);
        DrawCommonButton(1048.0f, 614.0f, 0.75f, "取消", cancelHov, false, -345.0f, 18.5);
    }
}

void TownPanelsUI::TickCreditsMenu(const InputState& input) {
    if (!input.leftPressed) return;
    if (HitCloseButton(1430.0f, 210.0f, input)) {
        PlayClick(0.75f);
        RequestClose();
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
    RequestClose();
}

void TownPanelsUI::RenderCreditsMenu(const InputState& input, uint64_t appTick) {
    (void)appTick;

    DrawRoundedPanel({0.0f, 0.0f, kLogicalWidth, kLogicalHeight}, 0x000000B3u, 0.0f, -321.0f);

    if (text_) {
        DrawTxtStyled("创作者名单", 960.0f, 244.0f, 36.0, 0xFFF9F2C6u,
                              360.0, TextStyleSpec::Title(true), -330.0f, true, true);
        DrawRoundedPanel({890.0f, 268.0f, 140.0f, 2.0f}, 0x73F9F2C6u, 0.0f, -330.0f);
        DrawTxtStyled("除爱发电支持者外，创作者名称均为B站ID", 960.0f, 288.0f, 18.0,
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
            DrawTxtStyled(labels[i], 920.0f - tw * 0.5f, ry, 22.0, 0xFFF9F2C6u,
                                  400.0, TextStyleSpec::Button(false), -330.0f, true, true);
            DrawTxtStyled(names[i], 1000.0f, ry, 22.0, 0xFFFFFFFFu,
                                  760.0, TextStyleSpec::Button(false), -330.0f);
        }
        DrawTxtStyled("ESC或鼠标右键退出", 960.0f, 798.0f, 17.0, 0xFFBAD6F0u,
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
            DrawSpr("spr_common_button", hov ? 1 : 0, bx + btnW * 0.5f, 730.0f,
                                 0.846f, 0.846f, 0.0f, ColorRGBA::White(), -330.0f);
        } else {
            DrawRoundedPanel({bx, 702.0f, btnW, btnH}, hov ? 0xE89128FFu : 0xCC741AFFu, 12.0f, -330.0f);
        }
        if (text_) {
            DrawTxtStyled(linkLabels[i], bx + btnW * 0.5f, 730.0f, 17.5, 0xFFFFFFFFu,
                                  btnW - 8.0f, TextStyleSpec::Button(true), -332.0f, true, true);
        }
    }

    DrawCloseButton(1430.0f, 210.0f, -335.0f, input);
}

} // namespace fvm
