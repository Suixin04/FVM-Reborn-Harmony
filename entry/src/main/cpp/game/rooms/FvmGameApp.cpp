#include "game/rooms/FvmGameApp.h"

#include "game/cards/delicious/DeliciousCards.h"
#include "game/cards/snow/SnowCards.h"
#include "game/cards/undersea/Phase4CardsB.h"
#include "game/cards/volcanic/Phase4CardsA.h"
#include "game/core/BattleEventBus.h"
#include "game/core/SaveManager.h"
#include "game/enemies/delicious/DeliciousEnemies.h"
#include "game/enemies/snow/SnowEnemies.h"
#include "game/enemies/undersea/Phase4EnemiesB.h"
#include "game/enemies/volcanic/Phase4EnemiesA.h"
#include "platform/OhosLog.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <fcntl.h>
#include <sys/stat.h>
#include <unistd.h>

namespace fvm {

namespace {

// HarmonyOS XComponent key codes (native_xcomponent_key_event.h)
constexpr int32_t kKeyR = 2034;
constexpr int32_t kKeyShiftLeft = 2047;
constexpr int32_t kKeyShiftRight = 2048;
constexpr int32_t kKeyTab = 2049;
constexpr int32_t kKeySpace = 2050;
constexpr int32_t kKeyEnter = 2054;
constexpr int32_t kKeyEsc = 2070;
constexpr int32_t kKeyF3 = 2092;

// Upstream objects/obj_game_init/Create_0.gml:80-105 default slot hotkeys:
// Slots 1..10 = 1..9, 0; Slots 11..16 = Q, W, E, R, T, Y; Slots 17..21 = A, S, D, F, G.
constexpr int32_t kDefaultSlotHotkeys[21] = {
    2001, 2002, 2003, 2004, 2005, 2006, 2007, 2008, 2009, 2000, // 1..9, 0
    2033, 2039, 2021, 2034, 2036, 2041,                         // Q, W, E, R, T, Y
    2017, 2035, 2020, 2022, 2023                                // A, S, D, F, G
};

// Upstream global.shovel_order (objects/obj_battle/Create_0.gml:113-114 & obj_shovel_slot/Step_0.gml:90-104):
// ["normal", "shield", "shield_outer", "lilypad", "coffee"] -> Main -> Overlay -> Base -> Floating.
constexpr CardLayer kShovelLayerOrder[4] = {
    CardLayer::Main,
    CardLayer::Overlay,
    CardLayer::Base,
    CardLayer::Floating
};

int32_t NormalizeAppKeyCode(int32_t code) {
    if (code >= 2104 && code <= 2113) {
        return 2000 + (code - 2104); // Numpad 0..9 -> 0..9
    }
    return code;
}

std::string FormatHotkeyCodeLabel(int32_t code) {
    const int32_t norm = NormalizeAppKeyCode(code);
    if (norm <= 0) return "";
    if (norm == kKeyTab) return "Tab";
    if (norm >= 2000 && norm <= 2009) {
        char buf[4] = {static_cast<char>('0' + (norm - 2000)), '\0', '\0', '\0'};
        return buf;
    }
    if (norm >= 2017 && norm <= 2042) {
        char buf[4] = {static_cast<char>('A' + (norm - 2017)), '\0', '\0', '\0'};
        return buf;
    }
    return "";
}

bool IsCardSlotUnlockLevelId(const std::string& lid) {
    return lid == "cookie_island" ||
           lid == "salad_island_land" ||
           lid == "salad_island_water" ||
           lid == "champagne_island_land" ||
           lid == "champagne_island_water" ||
           lid == "cocoa_island_daytime" ||
           lid == "curry_island_night";
}

// Ready Room authentic coordinates (upstream obj_readyroom_manager placed at x=32, y=0)
constexpr float kReadyDeckStartX = 867.0f;
constexpr float kReadyDeckY = 132.0f;
constexpr float kReadyDeckStepX = 82.0f;
constexpr int kReadyVisibleDeckCols = 11;

constexpr int kReadyPoolCols = 11;
constexpr int kReadyPoolVisibleRows = 4;
constexpr float kReadyPoolStartX = 872.0f;
constexpr float kReadyPoolStartY = 345.0f;
constexpr float kReadyPoolStepX = 84.0f;
constexpr float kReadyPoolStepY = 96.0f;
constexpr float kReadyPoolClipTop = 294.0f;
constexpr float kReadyPoolClipBottom = 684.0f;

// Battle Seed Bank authentic coordinates (upstream create_battle_slots & obj_flame_manager)
constexpr float kBattleFlameBoxX = 350.0f;
constexpr float kBattleFlameBoxY = 0.0f;
constexpr float kBattleSlotStartX = 535.0f;
constexpr float kBattleSlotY = 90.0f;
constexpr float kBattleSlotStepX = 90.0f;

// GuiStack.gml timing constants
constexpr float kRoomTransOutSec = 0.22f;
constexpr float kRoomTransInSec = 0.30f;
constexpr float kModalOpenSec = 0.28f;
constexpr float kModalCloseSec = 0.18f;
constexpr float kModalSlidePx = 260.0f;

float EaseOutQuad(float t) {
    t = std::clamp(t, 0.0f, 1.0f);
    const float inv = 1.0f - t;
    return 1.0f - inv * inv;
}

uint32_t ScaleArgbAlpha8Step(uint32_t argb, float factor) {
    const int step = std::clamp(static_cast<int>(std::lround(factor * 8.0f)), 0, 8);
    if (step >= 8) return argb;
    if (step <= 0) return argb & 0x00FFFFFFu;
    const uint32_t baseA = (argb >> 24) & 0xFFu;
    const uint32_t nextA = (baseA * static_cast<uint32_t>(step) + 4u) / 8u;
    return (argb & 0x00FFFFFFu) | (std::min<uint32_t>(255u, nextA) << 24);
}

void CopyGlobalConfigMeta(const SaveData& src, SaveData& dst) {
    for (const auto& kv : src.pcMeta) {
        if (kv.first == "pc_difficulty" || kv.first.rfind("cfg_", 0) == 0) {
            dst.pcMeta[kv.first] = kv.second;
        }
    }
}

struct WorldMapHotspot {
    const char* mapId;
    const char* name;
    const char* sprite;
    float cx;
    float cy;
    float scale;
    int reqLevel;
};

const WorldMapHotspot kWorldMapHotspots[] = {
    {"delicious_island", "美味岛",   "spr_world_map_delicious_land",  595.0f, 455.0f, 1.80f,  1},
    {"tower_cake",       "魔塔蛋糕", "spr_world_map_tower_cake",      700.0f, 797.0f, 1.80f,  8},
    {"volcanic_island",  "火山岛",   "spr_world_map_volcanic_island", 1270.0f, 780.0f, 1.80f, 21},
    {"floating_island",  "浮空岛",   "spr_world_map_floating_island", 1362.0f, 370.0f, 1.80f, 41},
    {"undersea_vortex",  "海底旋涡", "spr_world_map_undersea_vortex", 1362.0f, 520.0f, 1.80f, 20},
    {"volcanic_ruins",   "火山遗迹", "spr_world_map_volcanic_ruins",  1445.0f, 785.0f, 1.80f, 36},
    {"explore_camp",     "探险营地", "spr_world_map_explore_camp",    1132.0f, 547.0f, 1.80f, 20},
};

struct CardShapeSpriteOverride {
    const char* cardId;
    int shape;
    const char* sprite;
};

// Complete 74-entry authoritative table extracted from upstream scripts/slots_init/slots_init.gml
const CardShapeSpriteOverride kCardShapeSpriteOverrides[] = {
    {"coffee_pot", 2, "spr_coffee_pot_icon_2"},
    {"chocolate_bread", 1, "spr_chocolate_bread_icon_1"},
    {"cat_box", 0, "spr_cat_box_1"},
    {"rotating_coffee_pot", 2, "spr_rotating_coffee_pot_2_icon"},
    {"takoyaki", 1, "spr_takoyaki_icon_1"},
    {"takoyaki", 2, "spr_takoyaki_icon_2"},
    {"coffee_grounds", 0, "spr_coffee_grounds_icon"},
    {"coffee_grounds", 1, "spr_coffee_grounds_icon_1"},
    {"coffee_grounds", 2, "spr_coffee_grounds_icon_2"},
    {"melon_shield", 0, "spr_melon_shield_icon"},
    {"melon_shield", 1, "spr_melon_shield_icon_1"},
    {"melon_shield", 2, "spr_melon_shield_icon_2"},
    {"sausage", 0, "spr_sausage_land"},
    {"hamburger", 1, "spr_hamburger_1_icon"},
    {"hamburger", 2, "spr_hamburger_2_icon"},
    {"oil_lamp", 0, "spr_oil_lamp_icon"},
    {"oil_lamp", 1, "spr_oil_lamp_icon_1"},
    {"ventilation_fan", 1, "spr_ventilation_fan_1_icon"},
    {"ventilation_fan", 2, "spr_ventilation_fan_2_icon"},
    {"egg_boiler_pult", 0, "spr_egg_boiler_pult_icon"},
    {"egg_boiler_pult", 1, "spr_egg_boiler_pult_icon_1"},
    {"egg_boiler_pult", 2, "spr_egg_boiler_pult_icon_2"},
    {"ice_egg_boiler_pult", 0, "spr_ice_egg_boiler_pult_icon"},
    {"ice_egg_boiler_pult", 1, "spr_ice_egg_boiler_pult_icon_1"},
    {"ice_egg_boiler_pult", 2, "spr_ice_egg_boiler_pult_icon_2"},
    {"chocolate_pult", 0, "spr_chocolate_pult_icon"},
    {"chocolate_pult", 1, "spr_chocolate_pult_icon_1"},
    {"chocolate_pult", 2, "spr_chocolate_pult_icon_2"},
    {"firework_dragon", 2, "spr_firework_dragon_icon_2"},
    {"cat_chest", 0, "spr_cat_chest_1"},
    {"skewer_bomb", 0, "spr_skewer_bomb_icon"},
    {"hotdog_cannon", 1, "spr_hotdog_cannon_1_icon"},
    {"hotdog_cannon", 2, "spr_hotdog_cannon_2_icon"},
    {"cotton_candy", 0, "spr_cotton_candy_0_0"},
    {"cotton_candy", 1, "spr_cotton_candy_1_0"},
    {"cotton_candy", 2, "spr_cotton_candy_2_0"},
    {"dragon_fruit", 1, "spr_dragon_fruit_1_icon"},
    {"dragon_fruit", 2, "spr_dragon_fruit_2_icon"},
    {"pineapple_explosive_bread", 0, "spr_pineapple_explosive_bread_0_0"},
    {"pineapple_explosive_bread", 1, "spr_pineapple_explosive_bread_1_icon"},
    {"pineapple_explosive_bread", 2, "spr_pineapple_explosive_bread_2_icon"},
    {"ice_cream", 0, "spr_ice_cream_icon"},
    {"ice_cream", 1, "spr_ice_cream_icon_1"},
    {"ice_cream", 2, "spr_ice_cream_icon_2"},
    {"lightning_baguette", 0, "spr_lightning_baguette_icon"},
    {"lightning_baguette", 1, "spr_lightning_baguette_1_icon"},
    {"lightning_baguette", 2, "spr_lightning_baguette_2_icon"},
    {"magic_chicken", 0, "spr_magic_chicken_icon"},
    {"xinjiang_fried_noodles", 2, "spr_xinjiang_fried_noodles_icon_2"},
    {"king_long_bao", 0, "spr_king_long_bao_0_0"},
    {"king_long_bao", 1, "spr_king_long_bao_1_0"},
    {"king_long_bao", 2, "spr_king_long_bao_2_0"},
    {"king_triple_long_bao", 0, "spr_king_triple_long_bao_0_0"},
    {"king_triple_long_bao", 1, "spr_king_triple_long_bao_1_0"},
    {"king_triple_long_bao", 2, "spr_king_triple_long_bao_2_0"},
    {"tang_hu_lu", 0, "spr_tang_hu_lu_icon"},
    {"tang_hu_lu", 1, "spr_tang_hu_lu_icon_1"},
    {"tang_hu_lu", 2, "spr_tang_hu_lu_icon_2"},
    {"soda_bubble", 0, "spr_soda_bubble_icon"},
    {"soda_bubble", 1, "spr_soda_bubble_1_icon"},
    {"coal_starfish", 2, "spr_coal_starfish_2_icon"},
    {"horseshoe_crab_bread", 0, "spr_horseshoe_crab_bread_0_0"},
    {"horseshoe_crab_bread", 1, "spr_horseshoe_crab_bread_1_0"},
    {"curry_lobster_cannon", 0, "spr_curry_lobster_cannon_icon"},
    {"curry_lobster_cannon", 1, "spr_curry_lobster_cannon_1_icon"},
    {"curry_lobster_cannon", 2, "spr_curry_lobster_cannon_2_icon"},
    {"sugar_ball_pult", 0, "spr_sugar_ball_pult_icon"},
    {"sugar_ball_pult", 1, "spr_sugar_ball_pult_1_icon"},
    {"sugar_ball_pult", 2, "spr_sugar_ball_pult_2_icon"},
    {"fruit_tart", 1, "spr_fruit_tart_1_icon"},
    {"fruit_tart", 2, "spr_fruit_tart_2_icon"},
    {"cactus_sashimi", 1, "spr_cactus_sashimi_1_icon"},
    {"cactus_sashimi", 2, "spr_cactus_sashimi_2_icon"},
    {"roast_lizard_pult", 2, "spr_roast_lizard_pult_2_icon"},
};

float EaseOutCubic(float t) {
    t = std::clamp(t, 0.0f, 1.0f);
    const float inv = 1.0f - t;
    return 1.0f - inv * inv * inv;
}

std::string BossAvatarSprite(const DataCatalog& catalog, const std::string& bossId) {
    if (const BossDef* bd = catalog.FindBoss(bossId)) {
        if (!bd->iconSprite.empty()) return bd->iconSprite;
    }
    if (bossId == "mario_mouse") return "spr_mario_mouse_icon";
    if (bossId == "arno") return "spr_arno_icon";
    if (bossId == "temple_pharaoh") return "spr_pharaoh_icon";
    return "spr_" + bossId + "_icon";
}

bool IsSpecialShaderOffsetBossLevel(const std::string& levelId) {
    return levelId == "temple" || levelId == "abyss" || levelId == "cheese_castle" ||
           levelId == "macchiato_port" || levelId == "snowcap_volcano";
}

struct TownBuildingHotspot {
    const char* id;
    const char* name;
    float x;
    float y;
    float w;
    float h;
    int action;
};

const TownBuildingHotspot kTownBuildingHotspots[] = {
    {"tower_cake",  "魔塔蛋糕",   845.0f, 150.0f, 325.0f, 415.0f, 0},
    {"craft",       "合成屋",     510.0f, 155.0f, 330.0f, 335.0f, 1},
    {"shop",        "美味商城",   470.0f, 485.0f, 300.0f, 220.0f, 2},
    {"info_island", "情报岛灯塔", 1555.0f, 415.0f, 235.0f, 360.0f, 3},
    {"package",     "背包美食屋", 1270.0f, 110.0f, 280.0f, 310.0f, 4},
    {"task",        "任务树屋",   1210.0f, 410.0f, 310.0f, 260.0f, 5},
    {"tower_cake",  "魔塔蛋糕",   115.0f, 95.0f, 400.0f, 440.0f, 0},
};

const char* IslandNoticeMessageText(const std::string& key) {
    if (key == "volcanic_unlocked") return "你已解锁火山岛，\n可从世界地图前往";
    if (key == "floating_unlocked") return "你已解锁浮空岛，\n可从世界地图前往";
    if (key == "volcanic_entered") return "你已解锁海底旋涡和探险营地，\n可从世界地图前往";
    if (key == "floating_entered") return "你已解锁火山遗迹，\n可从世界地图前往";
    if (key == "camp_entered") return "你可以从探险港口中前往更多地图！\n不要忘记哦~";
    return "";
}

} // namespace

FvmGameApp::FvmGameApp(
    IFileSystem* fs,
    IRenderBackend* renderer,
    SpriteAtlasManager* sprites,
    AudioAssetManager* audio,
    TextAtlasCache* text
)
    : fs_(fs), renderer_(renderer), sprites_(sprites), audio_(audio), text_(text) {}

bool FvmGameApp::Initialize() {
    if (initialized_) return true;
    if (!fs_) return false;

    // Register all Phase 3 + Phase 4 cards, bullets, regular/elite enemies, 40 BOSSes, and map objects!
    RegisterDeliciousCardsAndBullets();
    RegisterPhase4CardsA();
    RegisterPhase4CardsB();
    RegisterSnowCardsAndBullets();
    RegisterDeliciousEnemies();
    RegisterPhase4EnemiesA();
    RegisterPhase4EnemiesB();
    RegisterSnowEnemies();
    RegisterAllMapObjects();

    std::string err;
    if (!catalog_.LoadAll(*fs_, &err)) {
        FVM_LOGE("FvmGameApp: DataCatalog::LoadAll failed: %s", err.c_str());
        return false;
    }
    if (!progression_.LoadAll(*fs_, catalog_, &err)) {
        FVM_LOGW("FvmGameApp: ProgressionSystem::LoadAll warning: %s", err.c_str());
    }
    catalog_.PopulateBattleWorld(battle_);

    shopPurpleCardIds_.clear();
    for (const auto& g : progression_.GetShopGoods()) {
        if (g.type == "card" && !g.IsCampShopItem() && !g.unlockItemId.empty()) {
            shopPurpleCardIds_.insert(g.unlockItemId);
        }
    }

    if (sprites_) {
        sprites_->Initialize();
    }
    if (audio_) {
        audio_->Initialize();
    }

    towerNodes_.clear();
    if (const WorldMapDef* tc = catalog_.FindMap("tower_cake")) {
        towerNodes_ = tc->levels;
    }

    currentMapId_ = "delicious_island";
    LoadCurrentMapNodes();

    LoadOrInitSave();
    RebuildAvailableCardPool();

    townPanels_.Bind(fs_, renderer_, sprites_, audio_, text_, &catalog_, &progression_, &saveData_);
    townPanels_.SetCallbacks(
        [this](const std::string& cid, int sh, int st, float cx, float cy, float sc, float dp,
               bool dim, bool sel, bool hov) {
            DrawCardWidget(cid, sh, st, cx, cy, sc, dp, dim, sel, hov);
        },
        [this](const std::string& cid, int sh) { return CardSpriteName(cid, sh); },
        [this](const std::string& msg) { ShowToast(msg, 135); },
        [this]() {
            RebuildAvailableCardPool();
            PersistSave();
            RefreshTaskTipMode();
        },
        [this](const LevelConfig& customCfg, const std::string& customTitle) {
            LaunchCustomLevel(customCfg, customTitle);
        },
        [this](const std::string& action) {
            if (savePickerRequestFn_) {
                savePickerRequestFn_(action);
            }
        }
    );
    townPanels_.SetExtendedMenuCallbacks(
        [this](int slot1to5) { SwitchSaveSlot(slot1to5); },
        [this](int slot1to5) { return QuerySaveSlotSummary(slot1to5); },
        [this]() { return GetActiveSaveSlot(); },
        [this](int difficulty, bool showPerfHud, bool pauseDim) {
            ApplyConfigChanged(difficulty, showPerfHud, pauseDim);
        },
        [this]() { UnlockAllSandbox(); }
    );
    townPanels_.SetHighFpsInterpChangedCallback([this](bool enabled) {
        if (highFpsInterpChangedFn_) highFpsInterpChangedFn_(enabled);
    });
    townPanels_.SetResetSaveSlotCallback([this]() { ResetActiveSaveSlot(); });

    initialized_ = true;
    EnterMenu();
    if (sprites_) {
        sprites_->PrefetchGroupAsync("UI", 6);
        sprites_->PrefetchGroupAsync("Default", 4);
    }
    FVM_LOGI("FvmGameApp Phase 4 initialized: %zu maps, %zu tower nodes, %zu unlocked cards in pool",
             catalog_.GetMaps().size(), towerNodes_.size(), availableCardPool_.size());
    return true;
}

void FvmGameApp::SetRenderAlpha(float alpha) {
    renderAlpha_ = std::clamp(alpha, 0.0f, 1.0f);
}

float FvmGameApp::LerpSnapAxis(float prev, float curr, float alpha) {
    if (std::fabs(curr - prev) > 160.0f) {
        return curr;
    }
    return prev + (curr - prev) * std::clamp(alpha, 0.0f, 1.0f);
}

bool FvmGameApp::IsHighFpsInterpEnabled() const {
    return progression_.IsHighFpsInterpEnabled(saveData_);
}

int FvmGameApp::GetUiAnimLevel() const {
    return std::clamp(progression_.GetConfigInt(saveData_, "cfg_ui_anim", 1), 0, 2);
}

float FvmGameApp::GetRoomTransitionAlpha() const {
    if (GetUiAnimLevel() <= 0 || roomTransMode_ == 0) {
        return 0.0f;
    }
    if (roomTransMode_ == 1) {
        const float p = std::clamp(roomTransElapsed_ / kRoomTransOutSec, 0.0f, 1.0f);
        return p * p;
    }
    const float p = std::clamp(roomTransElapsed_ / kRoomTransInSec, 0.0f, 1.0f);
    const float inv = 1.0f - p;
    return inv * inv * inv;
}

void FvmGameApp::StartRoomTransition(std::function<void()> onBlackAction) {
    if (GetUiAnimLevel() <= 0) {
        roomTransMode_ = 0;
        roomTransElapsed_ = 0.0f;
        roomTransAction_ = nullptr;
        inRoomTransCallback_ = true;
        if (onBlackAction) onBlackAction();
        inRoomTransCallback_ = false;
        roomFadeTicks_ = 0;
        return;
    }
    if (roomTransMode_ != 1) {
        const float curA = std::clamp(GetRoomTransitionAlpha(), 0.0f, 1.0f);
        roomTransMode_ = 1;
        roomTransElapsed_ = std::sqrt(curA) * kRoomTransOutSec;
    }
    roomTransAction_ = std::move(onBlackAction);
}

void FvmGameApp::StepRoomTransition() {
    if (roomTransMode_ == 0) return;
    if (GetUiAnimLevel() <= 0) {
        if (roomTransMode_ == 1 && roomTransAction_) {
            auto fn = std::move(roomTransAction_);
            roomTransAction_ = nullptr;
            inRoomTransCallback_ = true;
            fn();
            inRoomTransCallback_ = false;
        }
        roomTransMode_ = 0;
        roomTransElapsed_ = 0.0f;
        roomTransAction_ = nullptr;
        roomFadeTicks_ = 0;
        return;
    }
    roomTransElapsed_ += 1.0f / 60.0f;
    if (roomTransMode_ == 1) {
        if (roomTransElapsed_ >= kRoomTransOutSec) {
            roomTransMode_ = 2;
            roomTransElapsed_ = 0.0f;
            auto fn = std::move(roomTransAction_);
            roomTransAction_ = nullptr;
            inRoomTransCallback_ = true;
            if (fn) fn();
            inRoomTransCallback_ = false;
            roomFadeTicks_ = 0;
        }
    } else if (roomTransElapsed_ >= kRoomTransInSec) {
        roomTransMode_ = 0;
        roomTransElapsed_ = 0.0f;
    }
}

void FvmGameApp::OpenWorldMapModalAnimated() {
    worldMapModalOpen_ = true;
    worldMapClosing_ = false;
    if (GetUiAnimLevel() >= 1) {
        worldMapAnimElapsed_ = 0.0f;
        worldMapAnimProgress_ = 0.0f;
    } else {
        worldMapAnimElapsed_ = kModalOpenSec;
        worldMapAnimProgress_ = 1.0f;
    }
}

void FvmGameApp::RequestCloseWorldMapModal() {
    if (!worldMapModalOpen_) return;
    if (GetUiAnimLevel() <= 0) {
        CloseWorldMapModal();
        return;
    }
    if (!worldMapClosing_) {
        worldMapClosing_ = true;
        worldMapAnimElapsed_ = (1.0f - std::clamp(worldMapAnimProgress_, 0.0f, 1.0f)) * kModalCloseSec;
    }
}

void FvmGameApp::OpenCampPortModalAnimated() {
    campPortModalOpen_ = true;
    campPortClosing_ = false;
    if (GetUiAnimLevel() >= 1) {
        campPortAnimElapsed_ = 0.0f;
        campPortAnimProgress_ = 0.0f;
    } else {
        campPortAnimElapsed_ = kModalOpenSec;
        campPortAnimProgress_ = 1.0f;
    }
}

void FvmGameApp::RequestCloseCampPortModal() {
    if (!campPortModalOpen_) return;
    campPortCloseCountdown_ = 0;
    campPortPendingMapId_.clear();
    if (GetUiAnimLevel() <= 0) {
        campPortModalOpen_ = false;
        campPortClosing_ = false;
        campPortAnimElapsed_ = 0.0f;
        campPortAnimProgress_ = 1.0f;
        return;
    }
    if (!campPortClosing_) {
        campPortClosing_ = true;
        campPortAnimElapsed_ = (1.0f - std::clamp(campPortAnimProgress_, 0.0f, 1.0f)) * kModalCloseSec;
    }
}

void FvmGameApp::SetHighFpsInterpChangedCallback(std::function<void(bool)> cb) {
    highFpsInterpChangedFn_ = std::move(cb);
    townPanels_.SetHighFpsInterpChangedCallback([this](bool enabled) {
        if (highFpsInterpChangedFn_) highFpsInterpChangedFn_(enabled);
    });
    townPanels_.SetResetSaveSlotCallback([this]() { ResetActiveSaveSlot(); });
}

void FvmGameApp::RefreshTaskTipMode() {
    cachedTaskTipMode_ = progression_.ComputeTaskTipMode(saveData_);
}

void FvmGameApp::SnapshotBattleInterpolation() {
    std::unordered_map<EntityId, std::pair<float, float>> nextCards;
    for (const auto& up : battle_.GetCards()) {
        const CardBase* c = up.get();
        if (c && c->alive) nextCards[c->id] = {c->x, c->y};
    }
    prevCardPos_.swap(nextCards);

    std::unordered_map<EntityId, std::pair<float, float>> nextEnemies;
    for (const auto& up : battle_.GetEnemies()) {
        const EnemyBase* e = up.get();
        if (e && e->alive) nextEnemies[e->id] = {e->x, e->y};
    }
    prevEnemyPos_.swap(nextEnemies);

    std::unordered_map<EntityId, std::pair<float, float>> nextBullets;
    for (const auto& up : battle_.GetBullets()) {
        const BulletBase* b = up.get();
        if (b && b->alive) nextBullets[b->id] = {b->x, b->y};
    }
    prevBulletPos_.swap(nextBullets);

    std::unordered_map<uint32_t, std::pair<float, float>> nextTransientProjs;
    for (const auto& tp : SpriteAnimSystem::GetTransientProjectiles()) {
        if (tp.trackKey != 0u) nextTransientProjs[tp.trackKey] = {tp.x, tp.y};
    }
    prevTransientProjPos_.swap(nextTransientProjs);

    std::unordered_map<EntityId, std::pair<float, float>> nextFlames;
    for (const auto& fl : battle_.GetFlames()) {
        if (!fl.collected) nextFlames[fl.id] = {fl.x, fl.y};
    }
    prevFlamePos_.swap(nextFlames);

    std::unordered_map<int, std::pair<float, float>> nextGuards;
    for (const auto& g : battle_.GetRowGuards()) {
        if (g.alive) nextGuards[g.row] = {g.x, g.y};
    }
    prevGuardPos_.swap(nextGuards);
}

void FvmGameApp::ClearBattleInterpolation() {
    prevCardPos_.clear();
    prevEnemyPos_.clear();
    prevBulletPos_.clear();
    prevTransientProjPos_.clear();
    prevFlamePos_.clear();
    prevGuardPos_.clear();
}

void FvmGameApp::StopReadyPoolScrollMomentum() {
    readyPoolScrollTargetY_ = readyPoolScrollY_;
    prevReadyPoolScrollY_ = readyPoolScrollY_;
    readyPoolTouchDragging_ = false;
    readyScrollbarDragging_ = false;
    readyDragStartX_ = -9999.0f;
    readyDragStartY_ = -9999.0f;
}

bool FvmGameApp::IsChapterAccessible(const std::string& mapId) const {
    if (progression_.IsShowcaseUnlocked(saveData_, catalog_)) return true;
    if (mapId == "delicious_island") return true;
    if (!progression_.IsMapUnlocked(saveData_, mapId)) return false;
    auto isCleared = [this](const std::string& levelId) {
        auto it = saveData_.clearedLevels.find(levelId);
        return it != saveData_.clearedLevels.end() && it->second > 0;
    };
    if (mapId == "tower_cake") {
        return saveData_.playerLevel >= 8 || isCleared("temple");
    }
    if (mapId == "volcanic_island") {
        return saveData_.playerLevel >= 21 || isCleared("abyss");
    }
    if (mapId == "floating_island") {
        return saveData_.playerLevel >= 41 || isCleared("snowcap_volcano");
    }
    if (mapId == "volcanic_ruins") {
        return saveData_.playerLevel >= 36 || isCleared("snowcap_volcano");
    }
    if (mapId == "undersea_vortex" || mapId == "explore_camp" ||
        mapId == "thunder_snowy") {
        return saveData_.playerLevel >= 20;
    }
    if (mapId == "desert_trip") {
        return saveData_.playerLevel >= 20 || isCleared("chiffon_camp_daytime");
    }
    return true;
}

void FvmGameApp::StartCampPortRoute(const std::string& mapId) {
    if (mapId.empty()) return;
    campPortPendingMapId_ = mapId;
    campPortCloseCountdown_ = 2;
    if (audio_) audio_->PlaySfx("snd_button", 0.88f);
}

void FvmGameApp::TryShowIslandNotice() {
    if (room_ != RoomId::Map || islandNoticeOpen_) return;
    auto cleared = [this](const std::string& id) {
        auto it = saveData_.clearedLevels.find(id);
        return it != saveData_.clearedLevels.end() && it->second > 0;
    };
    auto shown = [this](const std::string& key) {
        auto it = saveData_.pcMeta.find("island_notices");
        if (it == saveData_.pcMeta.end() || it->second.empty()) return false;
        const std::string& all = it->second;
        size_t pos = 0;
        while (pos <= all.size()) {
            const size_t comma = all.find(',', pos);
            const size_t end = (comma == std::string::npos) ? all.size() : comma;
            if (all.substr(pos, end - pos) == key) return true;
            if (comma == std::string::npos) break;
            pos = comma + 1;
        }
        return false;
    };

    std::string key;
    if (cleared("abyss") && !shown("volcanic_unlocked")) {
        key = "volcanic_unlocked";
    } else if (cleared("snowcap_volcano") && !shown("floating_unlocked")) {
        key = "floating_unlocked";
    } else if (currentMapId_ == "volcanic_island" && !shown("volcanic_entered")) {
        key = "volcanic_entered";
    } else if (currentMapId_ == "floating_island" && !shown("floating_entered")) {
        key = "floating_entered";
    } else if (currentMapId_ == "explore_camp" && !shown("camp_entered")) {
        key = "camp_entered";
    }
    if (key.empty()) return;

    islandNoticeKey_ = key;
    islandNoticeOpen_ = true;
    auto& list = saveData_.pcMeta["island_notices"];
    if (!list.empty()) list += ",";
    list += key;
    if (initialized_) PersistSave();
}

bool FvmGameApp::TickIslandNotice(const InputState& input) {
    if (!islandNoticeOpen_) return false;
    if (input.lastKeyCode == kKeyEsc || input.rightPressed) {
        islandNoticeOpen_ = false;
        if (audio_) audio_->PlaySfx("snd_button", 0.75f);
        return true;
    }
    if (!input.leftPressed) return true;

    auto hitBtn = [&input](float cx) {
        return Rect{cx - 64.0f, 540.0f + 70.0f - 20.0f, 128.0f, 40.0f}
            .Contains(input.mouseX, input.mouseY);
    };
    if (islandNoticeKey_ == "camp_entered") {
        if (hitBtn(960.0f)) {
            islandNoticeOpen_ = false;
            if (audio_) audio_->PlaySfx("snd_button", 0.80f);
        }
        return true;
    }
    if (hitBtn(960.0f - 95.0f)) {
        islandNoticeOpen_ = false;
        OpenWorldMapModalAnimated();
        if (audio_) audio_->PlaySfx("snd_button", 0.85f);
        return true;
    }
    if (hitBtn(960.0f + 95.0f)) {
        islandNoticeOpen_ = false;
        if (audio_) audio_->PlaySfx("snd_button", 0.80f);
        return true;
    }
    return true;
}

void FvmGameApp::RenderIslandNotice() {
    if (!islandNoticeOpen_ || !renderer_) return;
    DrawRoundedPanel({0.0f, 0.0f, kLogicalWidth, kLogicalHeight}, 0x00000080u, 0.0f, -400.0f);
    if (sprites_) {
        sprites_->DrawSprite("spr_battle_escape_menu", 0, 960.0f, 540.0f, 1.5f, 1.5f, 0.0f,
                             ColorRGBA::White(), -410.0f);
    } else {
        DrawRoundedPanel({690.0f, 365.0f, 540.0f, 350.0f}, 0x261B12F5u, 24.0f, -410.0f);
    }
    if (text_) {
        text_->DrawTextStyled("解锁提示", 960.0f, 540.0f - 112.0f, 26.0, 0xFFFFFFFFu, 360.0,
                              TextStyleSpec::Title(true), -415.0f, true, true);
        text_->DrawTextStyled(IslandNoticeMessageText(islandNoticeKey_), 960.0f, 540.0f - 26.0f,
                              20.0, 0xFFFFFFFFu, 420.0, TextStyleSpec::Body(true),
                              -415.0f, true, true);
    }
    const bool single = (islandNoticeKey_ == "camp_entered");
    auto drawNoticeBtn = [&](float cx, const char* label) {
        const bool hov = Rect{cx - 64.0f, 610.0f - 20.0f, 128.0f, 40.0f}
                             .Contains(lastInput_.mouseX, lastInput_.mouseY);
        DrawCommonButton(cx, 610.0f, 0.75f, label, hov, false, -420.0f, 19.0);
    };
    if (single) {
        drawNoticeBtn(960.0f, "我知道了");
    } else {
        drawNoticeBtn(960.0f - 95.0f, "立即前往");
        drawNoticeBtn(960.0f + 95.0f, "知道了");
    }
}

std::string FvmGameApp::GlobalConfigPath() const {
    const std::string writable = fs_ ? fs_->GetWritableDir() : "";
    if (writable.empty()) return "";
    return writable + "/saves/config.json";
}

std::string FvmGameApp::SlotSaveFilePath(int slot1to5) const {
    const std::string writable = fs_ ? fs_->GetWritableDir() : "";
    if (writable.empty()) return "";
    const int idx0to4 = std::clamp(slot1to5, 1, 5) - 1;
    return writable + "/saves/save" + std::to_string(idx0to4) + ".json";
}

void FvmGameApp::MigrateLegacySlotFilesIfNeeded() const {
    const std::string writable = fs_ ? fs_->GetWritableDir() : "";
    if (writable.empty()) return;
    const std::string savesDir = writable + "/saves";
    const std::string save0Path = savesDir + "/save0.json";
    const std::string cfgPath = savesDir + "/config.json";
    // Migrate legacy 1-indexed save1..save5.json -> upstream 0-indexed save0..save4.json
    // in ascending order when neither save0.json nor config.json exists yet.
    if (::access(save0Path.c_str(), F_OK) == 0 || ::access(cfgPath.c_str(), F_OK) == 0) {
        return;
    }
    for (int legacySlot = 1; legacySlot <= 5; ++legacySlot) {
        const std::string oldPath = savesDir + "/save" + std::to_string(legacySlot) + ".json";
        const std::string newPath = savesDir + "/save" + std::to_string(legacySlot - 1) + ".json";
        if (::access(oldPath.c_str(), F_OK) == 0 && ::access(newPath.c_str(), F_OK) != 0) {
            ::rename(oldPath.c_str(), newPath.c_str());
        }
    }
}

int FvmGameApp::ReadActiveSlotMarker() const {
    const std::string writable = fs_ ? fs_->GetWritableDir() : "";
    if (writable.empty()) return 1;
    const std::string path = writable + "/saves/active_slot.txt";
    const int fd = ::open(path.c_str(), O_RDONLY | O_CLOEXEC);
    if (fd < 0) return 1;
    char buf[16] = {};
    const ssize_t n = ::read(fd, buf, sizeof(buf) - 1);
    ::close(fd);
    if (n <= 0) return 1;
    buf[n] = '\0';
    const int v = std::atoi(buf);
    return std::clamp(v, 1, 5);
}

void FvmGameApp::WriteActiveSlotMarker() const {
    const std::string writable = fs_ ? fs_->GetWritableDir() : "";
    if (writable.empty()) return;
    const std::string savesDir = writable + "/saves";
    ::mkdir(savesDir.c_str(), 0755);
    const std::string path = savesDir + "/active_slot.txt";
    const int fd = ::open(path.c_str(), O_WRONLY | O_CREAT | O_TRUNC | O_CLOEXEC, 0644);
    if (fd < 0) return;
    const std::string payload = std::to_string(activeSaveSlot_) + "\n";
    size_t done = 0;
    while (done < payload.size()) {
        const ssize_t n = ::write(fd, payload.data() + done, payload.size() - done);
        if (n <= 0) break;
        done += static_cast<size_t>(n);
    }
    ::close(fd);
}

void FvmGameApp::SyncSettingsFromSave() {
    playerTotalTimeFrames_ = progression_.GetPlayerTotalTimeFrames(saveData_);
    const int difficulty = std::clamp(progression_.GetGameDifficulty(saveData_), 0, 3);
    // Upstream 4-tier difficulty: 0=美味级, 1=火山级(default Normal), 2=浮空级(Hard), 3=星际级(Extreme)
    hardMode_ = (difficulty >= 2);
    showPerfBadge_ = progression_.GetConfigFlag(saveData_, "cfg_show_perf", false);
    pauseDimEnabled_ = progression_.GetConfigFlag(saveData_, "cfg_pause_dim", true);
    if (audio_) {
        const float bgm = std::clamp(progression_.GetConfigFloat(saveData_, "cfg_bgm_vol", 0.85f), 0.0f, 1.0f);
        const float sfx = std::clamp(progression_.GetConfigFloat(saveData_, "cfg_sfx_vol", 0.85f), 0.0f, 1.0f);
        audio_->SetBgmVolume(bgm);
        audio_->SetSfxVolume(sfx);
        audio_->SetMuted(progression_.GetConfigFlag(saveData_, "cfg_muted", false));
    }
}

void FvmGameApp::ApplyConfigChanged(int difficulty, bool showPerfHud, bool pauseDim) {
    hardMode_ = (std::clamp(difficulty, 0, 3) >= 2);
    showPerfBadge_ = showPerfHud;
    pauseDimEnabled_ = pauseDim;
    const std::string cfgPath = GlobalConfigPath();
    if (!cfgPath.empty()) {
        progression_.SaveGlobalConfig(cfgPath, saveData_);
    }
    if (room_ == RoomId::TowerCake) {
        RefreshTowerSelectionPreview();
    }
}

void FvmGameApp::RefreshSaveSlotSummaries() {
    for (int i = 0; i < 5; ++i) {
        saveSlotSummaries_[static_cast<size_t>(i)] = "空存档";
    }
    const std::string writable = fs_ ? fs_->GetWritableDir() : "";
    if (!writable.empty()) {
        MigrateLegacySlotFilesIfNeeded();
        for (int slot = 1; slot <= 5; ++slot) {
            const std::string path = SlotSaveFilePath(slot);
            SaveData sd{};
            if (SaveManager::LoadFromFile(path, sd, nullptr)) {
                char buf[64];
                std::snprintf(buf, sizeof(buf), "Lv.%d·%d金", sd.playerLevel, sd.gold);
                saveSlotSummaries_[static_cast<size_t>(slot - 1)] = buf;
            }
        }
    }
    if (activeSaveSlot_ >= 1 && activeSaveSlot_ <= 5 && saveData_.playerLevel >= 1) {
        char buf[64];
        std::snprintf(buf, sizeof(buf), "Lv.%d·%d金", saveData_.playerLevel, saveData_.gold);
        saveSlotSummaries_[static_cast<size_t>(activeSaveSlot_ - 1)] = buf;
    }
}

void FvmGameApp::InitFreshSave() {
    // 1:1 parity with upstream reset_file(file_slot) in scripts/load_file/load_file.gml:
    // level=1, exp=0, gold=0, max_slot=5, long_bao_gun, and 4 starter 0-star cards.
    saveData_ = SaveData{};
    saveData_.version = 1.8;
    saveData_.playerLevel = 1;
    saveData_.playerExp = 0;
    saveData_.gold = 0;
    saveData_.campCurrency = 0;
    saveData_.maxSkillLevel = 0;
    saveData_.eliteUnlocked = false;
    playerTotalTimeFrames_ = 0;

    progression_.SetPlayerName(saveData_, "Player");
    progression_.SetPlayerTotalTimeFrames(saveData_, 0);
    progression_.SetGameDifficulty(saveData_, 1);
    progression_.SetConfigInt(saveData_, "cfg_ui_anim", 1);
    progression_.EnsureStarterUnlocks(saveData_, catalog_);
}

void FvmGameApp::LoadOrInitSave() {
    const std::string writable = fs_ ? fs_->GetWritableDir() : "";
    const std::string cfgPath = GlobalConfigPath();
    activeSaveSlot_ = ReadActiveSlotMarker();
    if (!writable.empty()) {
        const std::string savesDir = writable + "/saves";
        ::mkdir(savesDir.c_str(), 0755);
        MigrateLegacySlotFilesIfNeeded();
        saveFilePath_ = SlotSaveFilePath(activeSaveSlot_);
        std::string err;
        if (SaveManager::LoadFromFile(saveFilePath_, saveData_, &err)) {
            progression_.EnsureStarterUnlocks(saveData_, catalog_);
            if (progression_.GetGameDifficulty(saveData_) >= 0 &&
                saveData_.pcMeta.find("pc_difficulty") == saveData_.pcMeta.end()) {
                progression_.SetGameDifficulty(saveData_, progression_.GetGameDifficulty(saveData_));
            }
            if (!cfgPath.empty()) {
                if (!progression_.LoadGlobalConfig(cfgPath, saveData_)) {
                    progression_.SaveGlobalConfig(cfgPath, saveData_);
                }
            }
            SyncSettingsFromSave();
            selectedDeckIds_ = saveData_.activeDeck;
            WriteActiveSlotMarker();
            RefreshSaveSlotSummaries();
            FVM_LOGI("Loaded existing save slot %d (%s): level=%d gold=%d cards=%zu cleared=%zu",
                     activeSaveSlot_, saveFilePath_.c_str(), saveData_.playerLevel, saveData_.gold,
                     saveData_.cards.size(), saveData_.clearedLevels.size());
            return;
        }
    }

    InitFreshSave();
    if (!cfgPath.empty()) {
        if (!progression_.LoadGlobalConfig(cfgPath, saveData_)) {
            progression_.SaveGlobalConfig(cfgPath, saveData_);
        }
    }
    SyncSettingsFromSave();
    selectedDeckIds_ = saveData_.activeDeck;
    if (!saveFilePath_.empty()) {
        SaveManager::SaveToFile(saveFilePath_, saveData_, nullptr);
    }
    WriteActiveSlotMarker();
    RefreshSaveSlotSummaries();
}

void FvmGameApp::ResetActiveSaveSlot() {
    const SaveData preservedGlobal = saveData_;
    const std::string cfgPath = GlobalConfigPath();
    if (!cfgPath.empty()) {
        progression_.SaveGlobalConfig(cfgPath, saveData_);
    }
    if (!saveFilePath_.empty()) {
        ::unlink(saveFilePath_.c_str());
    }
    InitFreshSave();
    CopyGlobalConfigMeta(preservedGlobal, saveData_);
    if (!cfgPath.empty()) {
        progression_.LoadGlobalConfig(cfgPath, saveData_);
    }
    WriteActiveSlotMarker();
    SyncSettingsFromSave();
    RebuildAvailableCardPool();

    // Upstream obj_edit_menu reset_file -> return cleanly to Delicious Town & delicious_island!
    currentMapId_ = "delicious_island";
    LoadCurrentMapNodes();
    returnToTowerCake_ = false;
    isCustomLabBattle_ = false;
    activePresetTab_ = 1;
    selectedDeckIds_ = saveData_.activeDeck;
    deckFirstVisibleSlot_ = 0;
    flyingCards_.clear();
    CloseWorldMapModal();
    campPortModalOpen_ = false;
    campPortClosing_ = false;
    campPortCloseCountdown_ = 0;
    campPortPendingMapId_.clear();
    islandNoticeOpen_ = false;
    enemyPreviewModalOpen_ = false;
    readyQuitConfirmOpen_ = false;
    readyGuideConfirmOpen_ = false;
    towerConfirmOpen_ = false;
    roomTransMode_ = 0;
    roomTransElapsed_ = 0.0f;
    roomTransAction_ = nullptr;
    if (initialized_) {
        EnterMenu();
    } else {
        RefreshTaskTipMode();
        PersistSave();
    }
}

void FvmGameApp::SwitchSaveSlot(int slot1to5) {
    const int slot = std::clamp(slot1to5, 1, 5);
    const SaveData preservedGlobal = saveData_;
    const std::string cfgPath = GlobalConfigPath();
    if (!saveFilePath_.empty()) {
        PersistSave();
    } else if (!cfgPath.empty()) {
        progression_.SaveGlobalConfig(cfgPath, saveData_);
    }
    activeSaveSlot_ = slot;
    const std::string writable = fs_ ? fs_->GetWritableDir() : "";
    if (!writable.empty()) {
        const std::string savesDir = writable + "/saves";
        ::mkdir(savesDir.c_str(), 0755);
        MigrateLegacySlotFilesIfNeeded();
        saveFilePath_ = SlotSaveFilePath(activeSaveSlot_);
    }
    SaveData loaded{};
    bool hasExisting = false;
    if (!saveFilePath_.empty()) {
        hasExisting = SaveManager::LoadFromFile(saveFilePath_, loaded, nullptr);
    }
    if (hasExisting) {
        saveData_ = std::move(loaded);
        progression_.EnsureStarterUnlocks(saveData_, catalog_);
    } else {
        InitFreshSave();
    }
    CopyGlobalConfigMeta(preservedGlobal, saveData_);
    if (!cfgPath.empty()) {
        progression_.LoadGlobalConfig(cfgPath, saveData_);
    }
    WriteActiveSlotMarker();
    SyncSettingsFromSave();
    RebuildAvailableCardPool();

    // Upstream obj_save_slot_select_btn/Mouse_4.gml:22 -> reset chapter/preset & return to room_menu
    currentMapId_ = "delicious_island";
    LoadCurrentMapNodes();
    returnToTowerCake_ = false;
    isCustomLabBattle_ = false;
    activePresetTab_ = 1;
    selectedDeckIds_ = saveData_.activeDeck;
    deckFirstVisibleSlot_ = 0;
    flyingCards_.clear();
    CloseWorldMapModal();
    campPortModalOpen_ = false;
    campPortClosing_ = false;
    campPortCloseCountdown_ = 0;
    campPortPendingMapId_.clear();
    islandNoticeOpen_ = false;
    enemyPreviewModalOpen_ = false;
    readyQuitConfirmOpen_ = false;
    readyGuideConfirmOpen_ = false;
    towerConfirmOpen_ = false;
    roomTransMode_ = 0;
    roomTransElapsed_ = 0.0f;
    roomTransAction_ = nullptr;
    if (initialized_) {
        EnterMenu();
    } else {
        RefreshTaskTipMode();
        PersistSave();
    }
}

std::string FvmGameApp::QuerySaveSlotSummary(int slot1to5) const {
    if (slot1to5 < 1 || slot1to5 > 5) return "";
    return saveSlotSummaries_[static_cast<size_t>(slot1to5 - 1)];
}

void FvmGameApp::PersistSave() {
    if (playerTotalTimeFrames_ > 0 || saveData_.pcMeta.count("pc_player_total_time") > 0) {
        progression_.SetPlayerTotalTimeFrames(saveData_, playerTotalTimeFrames_);
    }
    const std::string cfgPath = GlobalConfigPath();
    if (!cfgPath.empty()) {
        progression_.SaveGlobalConfig(cfgPath, saveData_);
    }
    if (!saveFilePath_.empty()) {
        std::string err;
        if (!SaveManager::SaveToFile(saveFilePath_, saveData_, &err)) {
            FVM_LOGW("PersistSave failed: %s", err.c_str());
        }
    }
    if (initialized_) {
        WriteActiveSlotMarker();
    }
    ++saveRevision_;
    RefreshSaveSlotSummaries();
}

void FvmGameApp::SetSavePickerRequestCallback(std::function<void(const std::string&)> cb) {
    savePickerRequestFn_ = std::move(cb);
}

bool FvmGameApp::ImportExternalSaveJson(const std::string& json) {
    SaveData imported{};
    if (!SaveManager::Deserialize(json, imported)) {
        return false;
    }
    const SaveData preservedGlobal = saveData_;
    bool importedHasGlobalCfg = false;
    for (const auto& kv : imported.pcMeta) {
        if (kv.first == "pc_difficulty" || kv.first.rfind("cfg_", 0) == 0) {
            importedHasGlobalCfg = true;
            break;
        }
    }
    saveData_ = std::move(imported);
    if (!importedHasGlobalCfg) {
        CopyGlobalConfigMeta(preservedGlobal, saveData_);
        const std::string cfgPath = GlobalConfigPath();
        if (!cfgPath.empty()) {
            progression_.LoadGlobalConfig(cfgPath, saveData_);
        }
    }
    progression_.EnsureStarterUnlocks(saveData_, catalog_);
    SyncSettingsFromSave();
    RebuildAvailableCardPool();
    if (!saveData_.activeDeck.empty()) {
        selectedDeckIds_ = saveData_.activeDeck;
    }
    RefreshTaskTipMode();
    PersistSave();
    ShowToast("已导入 PC 存档：Lv." + std::to_string(saveData_.playerLevel) +
              " · 卡片 " + std::to_string(saveData_.cards.size()) + " 张", 170);
    ++saveRevision_;
    return true;
}

std::string FvmGameApp::ExportSaveUpstreamV19Json() const {
    return SaveManager::SerializeUpstreamV19(saveData_);
}

void FvmGameApp::RebuildAvailableCardPool() {
    std::unordered_set<std::string> owned;
    owned.reserve(saveData_.cards.size());
    for (const auto& oc : saveData_.cards) {
        owned.insert(oc.id);
    }

    availableCardPool_.clear();
    availableCardPool_.reserve(catalog_.GetCards().size());
    // Preserve canonical cards.json order across all 84 cards
    for (const auto& def : catalog_.GetCards()) {
        if (owned.count(def.id) > 0) {
            availableCardPool_.push_back(def.id);
        }
    }
    if (!availableCardPool_.empty() &&
        std::find(availableCardPool_.begin(), availableCardPool_.end(), inspectedCardId_) == availableCardPool_.end()) {
        inspectedCardId_ = availableCardPool_.front();
    }
}

void FvmGameApp::UnlockAllSandbox() {
    progression_.UnlockAllShowcase(saveData_, catalog_);
    RebuildAvailableCardPool();
    PersistSave();
    RefreshTaskTipMode();
    ShowToast("★ 已解锁全图鉴沙盒：全部 86 张满转职卡片 + 9 大地图 + 全武器宝石食谱！", 165);
}

void FvmGameApp::LoadCurrentMapNodes() {
    activeMapNodes_.clear();
    const WorldMapDef* md = catalog_.FindMap(currentMapId_);
    if (!md) {
        currentMapId_ = "delicious_island";
        md = catalog_.FindMap(currentMapId_);
    }
    if (md) {
        activeMapNodes_ = md->levels;
    }
    selectedNodeIdx_ = 0;
    // Default Delicious Island cursor to cookie_island for welcoming first click
    if (currentMapId_ == "delicious_island") {
        for (size_t i = 0; i < activeMapNodes_.size(); ++i) {
            if (activeMapNodes_[i].id == "cookie_island") {
                selectedNodeIdx_ = static_cast<int>(i);
                break;
            }
        }
    }
}

void FvmGameApp::ShowToast(const std::string& msg, int durationFrames) {
    statusBanner_ = msg;
    statusBannerTimer_ = durationFrames;
}

FvmGameApp::Rect FvmGameApp::SpriteBounds(const std::string& spriteName, float x, float y, float scaleX, float scaleY) const {
    const SpriteMeta* sm = sprites_ ? sprites_->FindSprite(spriteName) : nullptr;
    if (!sm || sm->canvasWidth == 0 || sm->canvasHeight == 0) {
        return {x - 40.0f, y - 40.0f, 80.0f, 80.0f};
    }
    const float sx = std::abs(scaleX);
    const float sy = std::abs(scaleY);
    return {
        x - static_cast<float>(sm->originX) * sx,
        y - static_cast<float>(sm->originY) * sy,
        static_cast<float>(sm->canvasWidth) * sx,
        static_cast<float>(sm->canvasHeight) * sy
    };
}

void FvmGameApp::QuerySavedCardStarShape(
    const std::string& cardId,
    int& outStar,
    int& outShape,
    int& outMaxShape
) const {
    outStar = 0;
    outShape = 0;
    outMaxShape = 0;
    if (const OwnedCardSave* oc = progression_.FindOwnedCard(saveData_, cardId)) {
        outStar = std::clamp(oc->star, 0, ProgressionSystem::kMaxCardStarLevel);
        outMaxShape = std::clamp(oc->maxShape, 0, ProgressionSystem::kMaxCardShapeIndex);
        outShape = std::clamp(oc->shape, 0, ProgressionSystem::kMaxCardShapeIndex);
        if (const CardDef* cd = catalog_.FindCard(cardId)) {
            const int catMax = std::max(0, static_cast<int>(cd->shapes.size()) - 1);
            outShape = std::min(outShape, catMax);
            outMaxShape = std::min(outMaxShape, catMax);
        }
    }
}

std::string FvmGameApp::CardSlotFrameSprite(const std::string& cardId) const {
    if (cardId == "magic_chicken") return "spr_slot_black";
    if (shopPurpleCardIds_.count(cardId) > 0) return "spr_slot_purple";
    if (const CardDef* def = catalog_.FindCard(cardId)) {
        if (!def->cardSlotSprite.empty()) return def->cardSlotSprite;
    }
    return "spr_slot_blue";
}

std::string FvmGameApp::CardSpriteName(const std::string& cardId, int shape) const {
    // 1. Check equipped card attire icon override first
    const std::string attireSpr = progression_.GetCardEquippedSlotIconSprite(saveData_, cardId, shape);
    if (!attireSpr.empty() && (!sprites_ || sprites_->FindSprite(attireSpr) != nullptr)) {
        return attireSpr;
    }

    // 2. Check authoritative 74-entry slots_init.gml override table
    for (const auto& ov : kCardShapeSpriteOverrides) {
        if (ov.shape == shape && cardId == ov.cardId) {
            return ov.sprite;
        }
    }

    // 3. Standard spr_<id>_1 / spr_<id>_2 / spr_<id> convention
    if (shape > 0) {
        const std::string shaped = "spr_" + cardId + "_" + std::to_string(shape);
        if (!sprites_ || sprites_->FindSprite(shaped) != nullptr) {
            return shaped;
        }
        // Fallback to shape 0 override if higher shape shares base art
        for (const auto& ov : kCardShapeSpriteOverrides) {
            if (ov.shape == 0 && cardId == ov.cardId) {
                return ov.sprite;
            }
        }
    }
    return "spr_" + cardId;
}

void FvmGameApp::CollectLevelEnemyTypes() {
    levelEnemyIds_.clear();
    levelBossIds_.clear();
    auto pushBoss = [this](const std::string& bid) {
        if (!bid.empty() &&
            std::find(levelBossIds_.begin(), levelBossIds_.end(), bid) == levelBossIds_.end()) {
            levelBossIds_.push_back(bid);
        }
    };
    for (const auto& w : activeLevelCfg_.waves) {
        if (w.isBoss) {
            pushBoss(w.bossId);
            pushBoss(w.boss2Id);
        }
        for (const auto& sw : w.subwaves) {
            for (const auto& sp : sw.spawns) {
                if (sp.enemyId.empty()) continue;
                if (sp.isBoss || catalog_.FindBoss(sp.enemyId) != nullptr) {
                    pushBoss(sp.enemyId);
                } else {
                    if (std::find(levelEnemyIds_.begin(), levelEnemyIds_.end(), sp.enemyId) == levelEnemyIds_.end()) {
                        levelEnemyIds_.push_back(sp.enemyId);
                    }
                }
            }
        }
    }
}

void FvmGameApp::PrefetchActiveLevelAssets() {
    if (!sprites_) return;
    if (!activeLevelCfg_.mapSprite.empty()) {
        sprites_->PrefetchSpriteAsync(activeLevelCfg_.mapSprite);
    }
    sprites_->PrefetchGroupAsync("cards", 4);
    sprites_->PrefetchGroupAsync("bullet", 2);
    sprites_->PrefetchGroupAsync("effects", 3);
    if (!returnToTowerCake_ && currentMapId_ == "thunder_snowy") {
        sprites_->PrefetchGroupAsync("pack_snow_mountain", 6);
    }
    auto prefetchEnemy = [this](const std::string& id) {
        if (id.empty()) return;
        const std::string base = "spr_" + id;
        const std::string idle = base + "_idle";
        if (sprites_->FindSprite(base) != nullptr) sprites_->PrefetchSpriteAsync(base);
        if (sprites_->FindSprite(idle) != nullptr) sprites_->PrefetchSpriteAsync(idle);
    };
    for (const auto& id : levelEnemyIds_) prefetchEnemy(id);
    for (const auto& id : levelBossIds_) prefetchEnemy(id);
}

void FvmGameApp::InjectSnowyPioneerWaves(const std::string& levelNodeId) {
    if (returnToTowerCake_ || currentMapId_ != "thunder_snowy") return;
    if (!activeLevelCfg_.waves.empty()) return;

    std::string bossId = "olaf_mouse";
    if (levelNodeId.rfind("giant_sorbet", 0) == 0) bossId = "ice_giant_mouse";
    else if (levelNodeId.rfind("elsa_frappuccino", 0) == 0) bossId = "elsa_mouse";
    else if (levelNodeId.rfind("olaf_ice", 0) == 0) bossId = "olaf_mouse";

    auto makeSpawn = [](const std::string& id, int row, bool boss = false) {
        EnemySpawnEntry sp{};
        sp.enemyId = id;
        sp.row = row;
        sp.hpMultiplier = 1.0f;
        sp.isBoss = boss;
        return sp;
    };

    activeLevelCfg_.waves.clear();
    activeLevelCfg_.totalWaves = 5;
    activeLevelCfg_.eliteWave = 4;
    activeLevelCfg_.bossWave = 5;

    auto addWave = [this](int idx, bool elite, bool boss, const std::string& bossId,
                          std::initializer_list<EnemySpawnEntry> spawns,
                          int delayFrames) {
        WaveConfig wave{};
        wave.waveIndex = idx;
        wave.isElite = elite;
        wave.isBoss = boss;
        wave.bossId = bossId;
        SubWaveConfig sub{};
        sub.delayFrames = delayFrames;
        sub.minWaveFrames = 240;
        sub.maxWaveFrames = 1500;
        sub.spawns.assign(spawns.begin(), spawns.end());
        wave.subwaves.push_back(std::move(sub));
        activeLevelCfg_.waves.push_back(std::move(wave));
    };

    addWave(1, false, false, "", {
        makeSpawn("snow_normal_mouse", 1),
        makeSpawn("snow_football_fan_mouse", 3),
        makeSpawn("snow_normal_mouse", 5),
    }, 600);
    addWave(2, false, false, "", {
        makeSpawn("skiing_mouse", 2),
        makeSpawn("snow_balloon_mouse", 4),
        makeSpawn("snow_normal_mouse", 6),
    }, 600);
    addWave(3, false, false, "", {
        makeSpawn("ice_cart_mouse", 1),
        makeSpawn("snowball_mouse", 3),
        makeSpawn("snow_football_fan_mouse", 5),
    }, 600);
    addWave(4, true, false, "", {
        makeSpawn("snow_giant_mouse", 3),
        makeSpawn("snowball_mouse", 1),
        makeSpawn("skiing_mouse", 5),
    }, 600);
    addWave(5, false, true, bossId, {
        makeSpawn(bossId, 3, true),
        makeSpawn("snow_normal_mouse", 1),
        makeSpawn("snow_balloon_mouse", 5),
        makeSpawn("seal_mouse", 3),
    }, 600);
}

void FvmGameApp::BuildDefaultDeckForLevel(const LevelConfig& level, int presetMode) {
    bool hasWater = false;
    bool hasLava = false;
    for (const auto& row : level.grid) {
        for (const auto& c : row) {
            if (c.terrain == TerrainType::Water) hasWater = true;
            if (c.terrain == TerrainType::Lava) hasLava = true;
            for (const auto& obj : c.initialObjects) {
                if (obj == "lava") hasLava = true;
            }
        }
    }
    const bool isNight = (level.timeFeature == LevelTimeFeature::Night || level.timeFeature == LevelTimeFeature::Fog);
    const bool isFog = (level.timeFeature == LevelTimeFeature::Fog);
    const bool isSand = (level.timeFeature == LevelTimeFeature::Sandstorm || currentMapId_ == "desert_trip");
    const bool isUndersea = (currentMapId_ == "undersea_vortex");

    auto owns = [this](const std::string& cid) {
        return std::find(availableCardPool_.begin(), availableCardPool_.end(), cid) != availableCardPool_.end();
    };
    auto tryPush = [this, &owns](const std::string& cid) {
        if (owns(cid) && std::find(selectedDeckIds_.begin(), selectedDeckIds_.end(), cid) == selectedDeckIds_.end()) {
            selectedDeckIds_.push_back(cid);
        }
    };

    selectedDeckIds_.clear();
    // Always put primary flame producer in slot 0 (guarantees cookie_island slot 0 = small_fire!)
    if (isNight && owns("goblet_lamp") && presetMode != 0) {
        tryPush("goblet_lamp");
    } else {
        tryPush("small_fire");
    }
    if (isNight) tryPush("goblet_lamp");

    // Chapter-smart environmental counters when owned!
    if (hasWater) {
        tryPush("wooden_plate");
        tryPush("water_tea_cup");
    }
    if (isUndersea) {
        tryPush("soda_bubble");
        tryPush("curry_lobster_cannon");
        tryPush("horseshoe_crab_bread");
    }
    if (isFog || hasLava) {
        tryPush("oil_lamp");
        tryPush("ventilation_fan");
        tryPush("wooden_cork");
    }
    if (isSand) {
        tryPush("parsnip_salad");
        tryPush("ventilation_fan");
        tryPush("roast_lizard_pult");
    }

    if (presetMode == 2) {
        const char* assault[] = {
            "gatlin_long_bao", "triple_long_bao", "king_long_bao", "dragon_fruit",
            "double_long_bao", "xiao_long_bao", "triple_wine_rack", "brazier",
            "stinky_tofu_pult", "toast_bread", "coke_bomb", "kettle_bomb"
        };
        for (const char* c : assault) tryPush(c);
    } else if (presetMode == 3) {
        const char* fortress[] = {
            "gatlin_ice_long_bao", "ice_long_bao", "ice_egg_boiler_pult", "salad_pult",
            "melon_shield", "durian", "chocolate_bread", "toast_bread",
            "mouse_clip", "flour_sack", "ice_bucket_bomb", "coke_bomb"
        };
        for (const char* c : fortress) tryPush(c);
    } else {
        const char* balanced[] = {
            "xiao_long_bao", "double_long_bao", "ice_long_bao", "coffee_cup",
            "salad_pult", "stinky_tofu_pult", "toast_bread", "mouse_clip",
            "flour_sack", "coke_bomb"
        };
        for (const char* c : balanced) tryPush(c);
    }

    // Top up from availableCardPool_ if still below 8 cards
    for (const auto& cid : availableCardPool_) {
        if (static_cast<int>(selectedDeckIds_.size()) >= kReadyVisibleDeckCols) break;
        tryPush(cid);
    }

    const int maxSlots = std::clamp(progression_.GetMaxDeckSlots(saveData_), 1,
                                    ProgressionSystem::kAbsoluteMaxDeckSlots);
    const int initialCap = std::min(maxSlots, kReadyVisibleDeckCols);
    if (static_cast<int>(selectedDeckIds_.size()) > initialCap) {
        selectedDeckIds_.resize(static_cast<size_t>(initialCap));
    }
    deckFirstVisibleSlot_ = 0;
}

// ==================== Programmatic & User Navigation ====================

void FvmGameApp::EnterMenu() {
    if (!inRoomTransCallback_) {
        roomTransMode_ = 0;
        roomTransElapsed_ = 0.0f;
        roomTransAction_ = nullptr;
    }
    room_ = RoomId::Menu;
    roomFadeTicks_ = (!inRoomTransCallback_ && GetUiAnimLevel() >= 1) ? 14 : 0;
    pauseMenuOpen_ = false;
    pauseConfirmMode_ = 0;
    enemyPreviewModalOpen_ = false;
    readyQuitConfirmOpen_ = false;
    readyGuideConfirmOpen_ = false;
    towerConfirmOpen_ = false;
    CloseWorldMapModal();
    campPortModalOpen_ = false;
    campPortClosing_ = false;
    campPortCloseCountdown_ = 0;
    campPortPendingMapId_.clear();
    islandNoticeOpen_ = false;
    awaitingInitialPlayerPlacement_ = false;
    townPanels_.Close();
    battleBgmSilencedForPause_ = false;
    SyncSettingsFromSave();
    if (sprites_) sprites_->EvictUnusedExcept("maps", "player");
    if (audio_) audio_->PlayBgm("mus_town", 0.55f, true);
    RefreshTaskTipMode();
    if (initialized_) PersistSave();
}

bool FvmGameApp::SelectMap(const std::string& mapId) {
    if (mapId == "tower_cake") {
        EnterTowerCake();
        return true;
    }
    if (!catalog_.FindMap(mapId)) return false;
    currentMapId_ = mapId;
    LoadCurrentMapNodes();
    return true;
}

void FvmGameApp::EnterMap() {
    if (!inRoomTransCallback_) {
        roomTransMode_ = 0;
        roomTransElapsed_ = 0.0f;
        roomTransAction_ = nullptr;
    }
    if (currentMapId_ == "tower_cake") {
        currentMapId_ = "delicious_island";
    }
    LoadCurrentMapNodes();
    room_ = RoomId::Map;
    roomFadeTicks_ = (!inRoomTransCallback_ && GetUiAnimLevel() >= 1) ? 14 : 0;
    pauseMenuOpen_ = false;
    pauseConfirmMode_ = 0;
    enemyPreviewModalOpen_ = false;
    readyQuitConfirmOpen_ = false;
    towerConfirmOpen_ = false;
    CloseWorldMapModal();
    campPortModalOpen_ = false;
    campPortClosing_ = false;
    campPortCloseCountdown_ = 0;
    campPortPendingMapId_.clear();
    islandNoticeOpen_ = false;
    returnToTowerCake_ = false;
    isCustomLabBattle_ = false;
    awaitingInitialPlayerPlacement_ = false;
    townPanels_.Close();
    battleBgmSilencedForPause_ = false;
    SyncSettingsFromSave();
    if (sprites_) sprites_->EvictUnusedExcept("maps", "player");
    if (audio_) audio_->PlayBgm("mus_town", 0.55f, true);
    RefreshTaskTipMode();
    TryShowIslandNotice();
    if (initialized_) PersistSave();
}

void FvmGameApp::EnterTowerCake() {
    if (!inRoomTransCallback_) {
        roomTransMode_ = 0;
        roomTransElapsed_ = 0.0f;
        roomTransAction_ = nullptr;
    }
    room_ = RoomId::TowerCake;
    roomFadeTicks_ = (!inRoomTransCallback_ && GetUiAnimLevel() >= 1) ? 14 : 0;
    pauseMenuOpen_ = false;
    pauseConfirmMode_ = 0;
    enemyPreviewModalOpen_ = false;
    readyQuitConfirmOpen_ = false;
    towerConfirmOpen_ = false;
    CloseWorldMapModal();
    campPortModalOpen_ = false;
    campPortClosing_ = false;
    campPortCloseCountdown_ = 0;
    campPortPendingMapId_.clear();
    islandNoticeOpen_ = false;
    returnToTowerCake_ = true;
    isCustomLabBattle_ = false;
    awaitingInitialPlayerPlacement_ = false;
    townPanels_.Close();
    battleBgmSilencedForPause_ = false;
    SyncSettingsFromSave();
    if (towerNodes_.empty()) {
        if (const WorldMapDef* tc = catalog_.FindMap("tower_cake")) {
            towerNodes_ = tc->levels;
        }
    }
    RefreshTaskTipMode();
    towerSelectedIdx_ = std::clamp(towerSelectedIdx_, 0, std::max(0, static_cast<int>(towerNodes_.size()) - 1));
    towerPage_ = std::clamp((towerSelectedIdx_ / 15) + 1, 1, 5);
    RefreshTowerSelectionPreview();
    if (sprites_) sprites_->EvictUnusedExcept("maps", "player");
    if (audio_) audio_->PlayBgm("mus_menu", 0.55f, true);
    if (initialized_) PersistSave();
}

void FvmGameApp::SelectTowerNode(int towerNodeIndex) {
    if (towerNodes_.empty()) return;
    towerSelectedIdx_ = std::clamp(towerNodeIndex, 0, static_cast<int>(towerNodes_.size()) - 1);
    towerPage_ = std::clamp((towerSelectedIdx_ / 15) + 1, 1, 5);
    returnToTowerCake_ = true;
    RefreshTowerSelectionPreview();
}

void FvmGameApp::RefreshTowerSelectionPreview() {
    towerPreviewValid_ = false;
    towerPreviewEnemies_.clear();
    if (towerNodes_.empty()) return;
    towerSelectedIdx_ = std::clamp(towerSelectedIdx_, 0, static_cast<int>(towerNodes_.size()) - 1);
    const MapLevelNode& node = towerNodes_[static_cast<size_t>(towerSelectedIdx_)];
    const std::string& fileToLoad = (hardMode_ && !node.hardLevelFile.empty()) ? node.hardLevelFile : node.levelFile;
    std::string err;
    towerPreviewValid_ = catalog_.LoadLevel(*fs_, fileToLoad, towerPreviewCfg_, true, &err);
    if (towerPreviewValid_) {
        if (!node.levelSprite.empty() && (!sprites_ || sprites_->FindSprite(node.levelSprite) != nullptr)) {
            towerPreviewCfg_.mapSprite = node.levelSprite;
        } else if (towerPreviewCfg_.mapSprite.empty() ||
                   (sprites_ && sprites_->FindSprite(towerPreviewCfg_.mapSprite) == nullptr)) {
            towerPreviewCfg_.mapSprite = "spr_temple";
        }
        auto pushPreviewEnemy = [this](const std::string& eid) {
            if (!eid.empty() &&
                std::find(towerPreviewEnemies_.begin(), towerPreviewEnemies_.end(), eid) ==
                    towerPreviewEnemies_.end()) {
                towerPreviewEnemies_.push_back(eid);
            }
        };
        for (const auto& w : towerPreviewCfg_.waves) {
            if (w.isBoss) {
                pushPreviewEnemy(w.bossId);
                pushPreviewEnemy(w.boss2Id);
            }
            for (const auto& sw : w.subwaves) {
                for (const auto& sp : sw.spawns) {
                    pushPreviewEnemy(sp.enemyId);
                }
            }
        }
    }
}

void FvmGameApp::SelectLevel(const std::string& levelId) {
    // 1. Check current overland map first
    for (size_t i = 0; i < activeMapNodes_.size(); ++i) {
        if (activeMapNodes_[i].id == levelId) {
            selectedNodeIdx_ = static_cast<int>(i);
            returnToTowerCake_ = false;
            isCustomLabBattle_ = false;
            return;
        }
    }
    // 2. Search across all 8 maps in DataCatalog (including tower_cake)
    for (const auto& m : catalog_.GetMaps()) {
        for (size_t i = 0; i < m.levels.size(); ++i) {
            if (m.levels[i].id == levelId) {
                if (m.id == "tower_cake") {
                    SelectTowerNode(static_cast<int>(i));
                } else {
                    currentMapId_ = m.id;
                    activeMapNodes_ = m.levels;
                    selectedNodeIdx_ = static_cast<int>(i);
                    returnToTowerCake_ = false;
                    isCustomLabBattle_ = false;
                }
                return;
            }
        }
    }
}

void FvmGameApp::EnterReadyRoom() {
    isCustomLabBattle_ = false;
    RebuildAvailableCardPool();

    MapLevelNode node{};
    if (returnToTowerCake_) {
        if (towerNodes_.empty()) return;
        towerSelectedIdx_ = std::clamp(towerSelectedIdx_, 0, static_cast<int>(towerNodes_.size()) - 1);
        node = towerNodes_[static_cast<size_t>(towerSelectedIdx_)];
    } else {
        if (activeMapNodes_.empty()) LoadCurrentMapNodes();
        if (activeMapNodes_.empty()) return;
        selectedNodeIdx_ = std::clamp(selectedNodeIdx_, 0, static_cast<int>(activeMapNodes_.size()) - 1);
        node = activeMapNodes_[static_cast<size_t>(selectedNodeIdx_)];
    }

    const std::string& targetFile = (hardMode_ && !node.hardLevelFile.empty()) ? node.hardLevelFile : node.levelFile;
    std::string err;
    levelLoaded_ = catalog_.LoadLevel(*fs_, targetFile, activeLevelCfg_, true, &err);
    if (!levelLoaded_) {
        FVM_LOGE("Failed to load level %s: %s", targetFile.c_str(), err.c_str());
        ShowToast("关卡读取失败: " + err, 200);
        return;
    }
    // Upstream obj_battle/obj_readyroom_manager ALWAYS uses global.level_data.level_sprite (node.levelSprite)!
    if (!node.levelSprite.empty() && (!sprites_ || sprites_->FindSprite(node.levelSprite) != nullptr)) {
        activeLevelCfg_.mapSprite = node.levelSprite;
    } else if (activeLevelCfg_.mapSprite.empty() ||
               (sprites_ && sprites_->FindSprite(activeLevelCfg_.mapSprite) == nullptr)) {
        activeLevelCfg_.mapSprite = "spr_cookie_island";
    }
    activeBattleNode_ = node;
    if (hardMode_ && !node.hardLevelFile.empty()) {
        activeBattleNode_.name = node.name + " [困难]";
    }
    InjectSnowyPioneerWaves(node.id);

    CollectLevelEnemyTypes();
    activePresetTab_ = 1;
    BuildDefaultDeckForLevel(activeLevelCfg_, 1);
    flyingCards_.clear();
    enemyPreviewModalOpen_ = false;
    readyPreviewPage_ = 0;
    readyQuitConfirmOpen_ = false;
    readyGuideConfirmOpen_ = false;
    towerConfirmOpen_ = false;
    CloseWorldMapModal();
    campPortModalOpen_ = false;
    campPortClosing_ = false;
    townPanels_.Close();
    battleBgmSilencedForPause_ = false;
    SyncSettingsFromSave();
    battleStartAnimTicks_ = 0;
    deckFirstVisibleSlot_ = 0;
    readyPoolScrollY_ = 0.0f;
    prevReadyPoolScrollY_ = 0.0f;
    readyPoolScrollTargetY_ = 0.0f;
    readyPoolTouchDragging_ = false;
    readyScrollbarDragging_ = false;
    if (!selectedDeckIds_.empty()) {
        inspectedCardId_ = selectedDeckIds_.front();
    }
    if (!inRoomTransCallback_) {
        roomTransMode_ = 0;
        roomTransElapsed_ = 0.0f;
        roomTransAction_ = nullptr;
    }
    room_ = RoomId::Ready;
    roomFadeTicks_ = (!inRoomTransCallback_ && GetUiAnimLevel() >= 1) ? 14 : 0;
    PrefetchActiveLevelAssets();
    RefreshTaskTipMode();
    if (audio_) audio_->PlayBgm("mus_readyroom", 0.55f, true);
    if (initialized_) PersistSave();
}

void FvmGameApp::LaunchCustomLevel(const LevelConfig& customCfg, const std::string& customTitle) {
    RebuildAvailableCardPool();
    activeLevelCfg_ = customCfg;
    if (activeLevelCfg_.mapSprite.empty() ||
        (sprites_ && sprites_->FindSprite(activeLevelCfg_.mapSprite) == nullptr)) {
        activeLevelCfg_.mapSprite = "spr_cookie_island";
    }
    levelLoaded_ = true;
    isCustomLabBattle_ = true;
    returnToTowerCake_ = false;

    activeBattleNode_ = MapLevelNode{};
    activeBattleNode_.id = "laboratory_custom";
    activeBattleNode_.name = customTitle.empty() ? activeLevelCfg_.levelName : customTitle;
    activeBattleNode_.levelSprite = activeLevelCfg_.mapSprite;
    activeBattleNode_.preMusic = "mus_delicious_island_daytime_pre";
    activeBattleNode_.eliteMusic = "mus_delicious_island_daytime_elite";
    activeBattleNode_.bossMusic = "mus_delicious_island_daytime_boss";

    CollectLevelEnemyTypes();
    activePresetTab_ = 1;
    const int maxDeckSlots = std::clamp(progression_.GetMaxDeckSlots(saveData_), 1,
                                        ProgressionSystem::kAbsoluteMaxDeckSlots);
    selectedDeckIds_.clear();
    for (const auto& cid : saveData_.activeDeck) {
        if (static_cast<int>(selectedDeckIds_.size()) >= maxDeckSlots) break;
        if (std::find(availableCardPool_.begin(), availableCardPool_.end(), cid) != availableCardPool_.end() &&
            std::find(selectedDeckIds_.begin(), selectedDeckIds_.end(), cid) == selectedDeckIds_.end()) {
            selectedDeckIds_.push_back(cid);
        }
    }
    if (selectedDeckIds_.empty()) {
        BuildDefaultDeckForLevel(activeLevelCfg_, 1);
    }

    flyingCards_.clear();
    enemyPreviewModalOpen_ = false;
    readyPreviewPage_ = 0;
    readyQuitConfirmOpen_ = false;
    readyGuideConfirmOpen_ = false;
    towerConfirmOpen_ = false;
    CloseWorldMapModal();
    campPortModalOpen_ = false;
    campPortClosing_ = false;
    townPanels_.Close();
    battleBgmSilencedForPause_ = false;
    SyncSettingsFromSave();
    battleStartAnimTicks_ = 0;
    deckFirstVisibleSlot_ = 0;
    readyPoolScrollY_ = 0.0f;
    prevReadyPoolScrollY_ = 0.0f;
    readyPoolScrollTargetY_ = 0.0f;
    readyPoolTouchDragging_ = false;
    readyScrollbarDragging_ = false;
    if (!selectedDeckIds_.empty()) {
        inspectedCardId_ = selectedDeckIds_.front();
    }
    if (!inRoomTransCallback_) {
        roomTransMode_ = 0;
        roomTransElapsed_ = 0.0f;
        roomTransAction_ = nullptr;
    }
    room_ = RoomId::Ready;
    roomFadeTicks_ = (!inRoomTransCallback_ && GetUiAnimLevel() >= 1) ? 14 : 0;
    PrefetchActiveLevelAssets();
    RefreshTaskTipMode();
    if (audio_) audio_->PlayBgm("mus_readyroom", 0.55f, true);
    ShowToast("已载入实验室自定义关卡：" + activeBattleNode_.name, 140);
}

bool FvmGameApp::StartBattle(bool interactivePlayerPlacement) {
    if (!levelLoaded_ || selectedDeckIds_.empty()) return false;

    // Persist active selected deck across battles (upstream obj_battlestart_button parity).
    saveData_.activeDeck = selectedDeckIds_;

    // Apply active Cookbook recipe stat bonuses to BattleWorld card definitions!
    progression_.ApplyBonusesToBattleWorld(battle_, catalog_, saveData_);

    const int maxDeckSlots = std::clamp(progression_.GetMaxDeckSlots(saveData_), 1,
                                        ProgressionSystem::kAbsoluteMaxDeckSlots);
    std::vector<CardSlotSelection> deck;
    deck.reserve(std::min(selectedDeckIds_.size(), static_cast<size_t>(maxDeckSlots)));
    for (const auto& cid : selectedDeckIds_) {
        if (static_cast<int>(deck.size()) >= maxDeckSlots) break;
        const CardDef* def = battle_.FindCardDef(cid);
        if (!def) def = catalog_.FindCard(cid);
        if (!def) continue;

        int star = 0;
        int shape = 0;
        int maxShape = 0;
        QuerySavedCardStarShape(cid, star, shape, maxShape);

        CardSlotSelection sel{};
        sel.cardId = cid;
        sel.shape = shape;
        sel.star = star;
        if (const OwnedCardSave* oc = progression_.FindOwnedCard(saveData_, cid)) {
            sel.gemId = oc->gemId;
            sel.attireId = oc->attireId;
            sel.skill = std::clamp(oc->skill, 0, 8);
        }
        if (sel.skill == 0) {
            auto skillIt = saveData_.materials.find("pc_card_skill:" + cid);
            if (skillIt != saveData_.materials.end() && skillIt->second > 0) {
                sel.skill = std::clamp(skillIt->second, 0, 8);
            }
        }
        const CardShapeStats& st = def->GetShape(sel.shape);
        const int starIdx = std::clamp(sel.star, 0, kMaxCardStars - 1);
        sel.maxCooldown = st.cooldown[static_cast<size_t>(starIdx)];
        sel.cooldownRemaining = 0;
        deck.push_back(sel);
    }
    if (deck.empty()) return false;

    BattleEventBus::Instance().Clear();
    activeVfx_.clear();
    dyingEnemies_.clear();
    armorDrops_.clear();
    flyingFlames_.clear();
    floatingLabels_.clear();
    hugeWaveBannerActive_ = false;
    hugeWaveBannerElite_ = false;
    hugeWaveBannerTimer_ = 0;
    hugeWaveBannerScale_ = 0.2f;
    hugeWaveBannerAlpha_ = 0.0f;
    ClearBattleInterpolation();

    const uint32_t seed = static_cast<uint32_t>(20261215u + appTick_);
    LevelConfig battleCfg = activeLevelCfg_;
    const int difficulty = std::clamp(progression_.GetGameDifficulty(saveData_), 0, 3);
    if (difficulty <= 0) {
        battleCfg.startingFlame += 150;
    }
    // Single-settlement difficulty rules inside BattleWorld (no pre-multiplied sp.hpMultiplier!).
    battle_.InitializeLevel(battleCfg, deck, seed);
    SpriteAnimSystem::ConfigureBattleSessionRules(
        battle_, saveData_.eliteUnlocked || isCustomLabBattle_, difficulty, returnToTowerCake_);
    battle_.SetDifficultyHpRatio(difficulty >= 2 ? 0.5f : 0.2f);

    const std::string hazardMapId = isCustomLabBattle_
        ? "laboratory"
        : (returnToTowerCake_ ? "tower_cake" : currentMapId_);
    mapHazards_.ResetForLevel(hazardMapId, activeBattleNode_.id, activeLevelCfg_, seed);
    const bool isThunderSnowyBattle =
        (!isCustomLabBattle_ && !returnToTowerCake_ && currentMapId_ == "thunder_snowy") ||
        mapHazards_.GetMapId() == "thunder_snowy";
    if (isThunderSnowyBattle) {
        if (activeBattleNode_.id == "olaf_ice_daytime") {
            mapHazards_.EnableSnowstorm(5.0f);
        } else {
            mapHazards_.EnableSnowstorm(12.0f);
        }
    }

    const bool isUnderseaBattle =
        (!isCustomLabBattle_ && !returnToTowerCake_ && currentMapId_ == "undersea_vortex") ||
        (mapHazards_.GetMapId() == "undersea_vortex");
    battle_.EnableRowGuards(true, isUnderseaBattle);
    playerSys_.ResetForBattle(battle_, saveData_, progression_);
    awaitingInitialPlayerPlacement_ = interactivePlayerPlacement;
    if (awaitingInitialPlayerPlacement_) {
        playerSys_.SetDeployArmed(true);
        battle_.SetPaused(true);
    } else {
        playerSys_.SetDeployArmed(false);
        battle_.SetPaused(false);
    }
    wasPlayerDeployed_ = false;

    prevSlotCooldowns_.assign(deck.size(), 0);
    slotReadyFlashTicks_.assign(deck.size(), 0);

    heldSlotIdx_ = -1;
    holdingShovel_ = false;
    draggingAction_ = false;
    pointerStartedOnSlot_ = false;
    flameWarningTicks_ = 0;
    flamePopTicks_ = 0;
    battleShakeTicks_ = 0;
    screenFlashTicks_ = 0;
    screenFlashMaxTicks_ = 20;
    screenFlashRgb_ = 0xFFFFFF00u;
    pauseMenuOpen_ = false;
    pauseConfirmMode_ = 0;
    settlementHandled_ = false;
    settlementTimer_ = 0;
    settlementStage_ = 0;
    lastVictoryFirstClear_ = false;
    flameAgeFrames_.clear();
    autoCollectFlame_ = true;
    speedMultiplier_ = 1;
    lastVictorySummary_ = LevelVictorySummary{};
    battleStartAnimTicks_ = 0;
    lastMusicPhase_ = 0;
    lastProgressWave_ = 0;
    waveProgressTicks_ = 0;
    battleBgmSilencedForPause_ = false;
    SyncSettingsFromSave();
    pendingBattleGuideTip_.clear();
    battleGuideTipDelayTicks_ = 0;
    if (!isCustomLabBattle_) {
        if (activeBattleNode_.id == "aloe_dune_night") {
            pendingBattleGuideTip_ = "使用防风草沙拉抵御龙卷风";
            battleGuideTipDelayTicks_ = 60;
        } else if (activeBattleNode_.id == "hippophae_oasis") {
            pendingBattleGuideTip_ = "使用换气扇吹散沙尘暴";
            battleGuideTipDelayTicks_ = 60;
        }
    }
    if (!inRoomTransCallback_) {
        roomTransMode_ = 0;
        roomTransElapsed_ = 0.0f;
        roomTransAction_ = nullptr;
    }
    room_ = RoomId::Battle;
    roomFadeTicks_ = (!inRoomTransCallback_ && GetUiAnimLevel() >= 1) ? 14 : 0;
    RefreshTaskTipMode();
    if (!isCustomLabBattle_) {
        statusBanner_.clear();
        statusBannerTimer_ = 0;
    }
    UpdateBattleMusic();
    SyncBattleBgmPauseState();
    if (initialized_) PersistSave();
    return true;
}

void FvmGameApp::OnBackground() {
    if (room_ == RoomId::Battle && battle_.GetOutcome() == BattleOutcome::InProgress &&
        progression_.GetConfigFlag(saveData_, "cfg_lose_focus_pause", true)) {
        battle_.SetPaused(true);
    }
    PersistSave();
}

void FvmGameApp::OnLowMemory() {
    if (sprites_) {
        sprites_->EvictUnusedExcept("maps", "UI");
    }
}

void FvmGameApp::SetPaused(bool paused) {
    if (awaitingInitialPlayerPlacement_ && room_ == RoomId::Battle) {
        battle_.SetPaused(true);
        SyncBattleBgmPauseState();
        return;
    }
    battle_.SetPaused(paused);
    SyncBattleBgmPauseState();
}

int32_t FvmGameApp::GetShovelHotkeyCode() const {
    return NormalizeAppKeyCode(progression_.GetConfigInt(saveData_, "cfg_key_shovel", kKeyTab));
}

int32_t FvmGameApp::GetSlotHotkeyCode(int slotIdx0to20) const {
    if (slotIdx0to20 < 0 || slotIdx0to20 >= 21) return 0;
    const std::string cfgKey = "cfg_key_slot_" + std::to_string(slotIdx0to20 + 1);
    return NormalizeAppKeyCode(
        progression_.GetConfigInt(saveData_, cfgKey, kDefaultSlotHotkeys[slotIdx0to20]));
}

std::string FvmGameApp::GetSlotHotkeyLabel(int slotIdx0to20) const {
    return FormatHotkeyCodeLabel(GetSlotHotkeyCode(slotIdx0to20));
}

bool FvmGameApp::MatchesHotkeyCode(int32_t pressedKeyCode, int32_t boundKeyCode) const {
    if (pressedKeyCode <= 0 || boundKeyCode <= 0) return false;
    return NormalizeAppKeyCode(pressedKeyCode) == NormalizeAppKeyCode(boundKeyCode);
}

int FvmGameApp::MatchPressedSlotHotkey(int32_t pressedKeyCode, int maxSlots) const {
    if (pressedKeyCode <= 0) return -1;
    const int cap = std::clamp(maxSlots, 0, 21);
    const int32_t normPressed = NormalizeAppKeyCode(pressedKeyCode);
    for (int i = 0; i < cap; ++i) {
        if (GetSlotHotkeyCode(i) == normPressed) {
            return i;
        }
    }
    return -1;
}

void FvmGameApp::SyncBattleBgmPauseState() {
    if (!audio_) return;
    const bool shouldSilence =
        (room_ == RoomId::Battle &&
         battle_.GetOutcome() == BattleOutcome::InProgress &&
         battle_.IsPaused() &&
         !awaitingInitialPlayerPlacement_ &&
         !townPanels_.IsOpen());
    if (shouldSilence && !battleBgmSilencedForPause_) {
        audio_->SetBgmVolume(0.0f);
        battleBgmSilencedForPause_ = true;
    } else if (!shouldSilence && battleBgmSilencedForPause_) {
        battleBgmSilencedForPause_ = false;
        const float bgm = std::clamp(progression_.GetConfigFloat(saveData_, "cfg_bgm_vol", 0.85f), 0.0f, 1.0f);
        audio_->SetBgmVolume(bgm);
    }
}

bool FvmGameApp::CanConsumeBack() const {
    if (!initialized_) return false;
    if (townPanels_.IsOpen() || enemyPreviewModalOpen_ || campPortModalOpen_ ||
        worldMapModalOpen_ || islandNoticeOpen_ || readyGuideConfirmOpen_) {
        return true;
    }
    return room_ != RoomId::Menu;
}

bool FvmGameApp::HandleBackNavigation() {
    if (!initialized_) return false;
    if (townPanels_.IsOpen()) {
        townPanels_.HandleBack();
        if (!townPanels_.IsOpen()) RefreshTaskTipMode();
        SyncBattleBgmPauseState();
        return true;
    }
    if (islandNoticeOpen_) {
        islandNoticeOpen_ = false;
        return true;
    }
    if (enemyPreviewModalOpen_) {
        enemyPreviewModalOpen_ = false;
        return true;
    }
    if (campPortModalOpen_) {
        campPortModalOpen_ = false;
        campPortClosing_ = false;
        campPortCloseCountdown_ = 0;
        campPortPendingMapId_.clear();
        return true;
    }
    if (worldMapModalOpen_) {
        CloseWorldMapModal();
        return true;
    }
    if (room_ == RoomId::TowerCake && towerConfirmOpen_) {
        towerConfirmOpen_ = false;
        return true;
    }
    if (room_ == RoomId::Ready && readyGuideConfirmOpen_) {
        readyGuideConfirmOpen_ = false;
        return true;
    }
    if (room_ == RoomId::Ready && readyQuitConfirmOpen_) {
        readyQuitConfirmOpen_ = false;
        return true;
    }
    if (room_ == RoomId::Battle) {
        if (battle_.GetOutcome() != BattleOutcome::InProgress) {
            if (battle_.GetOutcome() == BattleOutcome::Defeat && !isCustomLabBattle_) {
                ReturnToReadyRoomFromDefeat();
            } else {
                ExitBattleToOrigin();
            }
        } else if (pauseConfirmMode_ != 0) {
            pauseConfirmMode_ = 0;
        } else {
            pauseMenuOpen_ = !pauseMenuOpen_;
            SetPaused(pauseMenuOpen_);
        }
        return true;
    }
    if (room_ == RoomId::Ready) {
        if (isCustomLabBattle_) {
            EnterMenu();
            townPanels_.Open(TownPanelKind::Laboratory);
        } else if (returnToTowerCake_) {
            EnterTowerCake();
        } else {
            EnterMap();
        }
        return true;
    }
    if (room_ == RoomId::Map || room_ == RoomId::TowerCake) {
        EnterMenu();
        return true;
    }
    return false;
}

// ==================== Modal & Dock Dispatch ====================

bool FvmGameApp::TryHandleTownBottomDockClick(const InputState& input, float anchorX, float anchorY) {
    if (!input.leftPressed) return false;

    struct DockItem { const char* spr; float ox; float oy; float sc; TownPanelKind kind; };
    const DockItem items[] = {
        {"spr_info_btn",     -470.0f, -10.0f, 0.40f, TownPanelKind::InfoIsland},
        {"spr_task_btn",     -370.0f,  -5.0f, 0.90f, TownPanelKind::Task},
        {"spr_craft_btn",    -290.0f,  -5.0f, 0.90f, TownPanelKind::Craft},
        {"spr_cookbook_btn", -207.0f,  -5.0f, 0.90f, TownPanelKind::Cookbook},
        {"spr_shop_btn",     -127.0f,  -5.0f, 0.90f, TownPanelKind::Shop},
        {"spr_package_btn",   -45.0f,  -5.0f, 0.90f, TownPanelKind::Package},
    };
    for (const auto& d : items) {
        if (SpriteBounds(d.spr, anchorX + d.ox, anchorY + d.oy, d.sc, d.sc).Contains(input.mouseX, input.mouseY)) {
            if (audio_) audio_->PlaySfx("snd_button", 0.80f);
            if (room_ == RoomId::Ready) StopReadyPoolScrollMomentum();
            if (initialized_) PersistSave();
            townPanels_.Open(d.kind, inspectedCardId_);
            return true;
        }
    }
    if (SpriteBounds("spr_quit_btn", anchorX + 35.0f, anchorY - 5.0f, 0.90f, 0.90f).Contains(input.mouseX, input.mouseY)) {
        if (audio_) audio_->PlaySfx("snd_button", 0.78f);
        if (room_ == RoomId::Map || room_ == RoomId::TowerCake) {
            StartRoomTransition([this]() { EnterMenu(); });
        } else if (room_ == RoomId::Ready) {
            StopReadyPoolScrollMomentum();
            readyQuitConfirmOpen_ = true;
            if (initialized_) PersistSave();
        } else {
            showPerfBadge_ = !showPerfBadge_;
            ShowToast(showPerfBadge_ ? "已开启性能帧率角标" : "已隐藏性能帧率角标", 100);
        }
        return true;
    }
    return false;
}

bool FvmGameApp::TickWorldMapModal(const InputState& input) {
    if (!worldMapModalOpen_) return false;

    if (GetUiAnimLevel() <= 0) {
        if (worldMapClosing_) {
            CloseWorldMapModal();
            return true;
        }
        worldMapAnimProgress_ = 1.0f;
        worldMapAnimElapsed_ = kModalOpenSec;
    } else {
        const float dur = worldMapClosing_ ? kModalCloseSec : kModalOpenSec;
        worldMapAnimElapsed_ += 1.0f / 60.0f;
        const float p = std::clamp(worldMapAnimElapsed_ / dur, 0.0f, 1.0f);
        worldMapAnimProgress_ = worldMapClosing_ ? (1.0f - EaseOutCubic(p)) : EaseOutCubic(p);
        if (worldMapClosing_) {
            if (p >= 1.0f) {
                CloseWorldMapModal();
            }
            return true;
        }
    }

    if (input.lastKeyCode == kKeyEsc || input.rightPressed) {
        RequestCloseWorldMapModal();
        if (audio_) audio_->PlaySfx("snd_button", 0.75f);
        return true;
    }

    if (!input.leftPressed) return true;

    // Original close button: spr_world_map_close_btn @(960+620, 540-410) @1.8
    if (SpriteBounds("spr_world_map_close_btn", 1580.0f, 130.0f, 1.8f, 1.8f)
            .Contains(input.mouseX, input.mouseY)) {
        RequestCloseWorldMapModal();
        if (audio_) audio_->PlaySfx("snd_button", 0.78f);
        return true;
    }

    // Center Delicious Town button: spr_world_map_btn @(960+15, 540-160) @1.8
    if (SpriteBounds("spr_world_map_btn", 975.0f, 380.0f, 1.8f, 1.8f)
            .Contains(input.mouseX, input.mouseY)) {
        if (audio_) audio_->PlaySfx("snd_button", 0.85f);
        CloseWorldMapModal();
        StartRoomTransition([this]() { EnterMenu(); });
        return true;
    }

    auto jumpToChapter = [this](const char* mapId, const char* name, int reqLv) {
        const bool unlocked = IsChapterAccessible(mapId);
        if (!unlocked) {
            if (audio_) audio_->PlaySfx("snd_button", 0.65f);
            ShowToast("达到 Lv." + std::to_string(reqLv) + " 解锁【" + name + "】", 145);
            return;
        }
        if (audio_) audio_->PlaySfx("snd_button", 0.88f);
        const std::string targetId = mapId;
        CloseWorldMapModal();
        StartRoomTransition([this, targetId]() {
            if (targetId == "tower_cake") {
                EnterTowerCake();
            } else {
                SelectMap(targetId);
                EnterMap();
            }
        });
    };

    // 7 original chapter buttons (desert_trip lives only inside obj_camp_port_menu).
    for (const auto& hs : kWorldMapHotspots) {
        const Rect hr = SpriteBounds(hs.sprite, hs.cx, hs.cy, hs.scale, hs.scale);
        if (hr.Contains(input.mouseX, input.mouseY)) {
            jumpToChapter(hs.mapId, hs.name, hs.reqLevel);
            return true;
        }
    }

    return true;
}

void FvmGameApp::RenderWorldMapModal() {
    if (!worldMapModalOpen_ || !renderer_) return;

    const float pnlO = (GetUiAnimLevel() >= 1) ? std::clamp(worldMapAnimProgress_, 0.0f, 1.0f) : 1.0f;
    if (pnlO <= 0.004f) return;
    const float slideY = (1.0f - pnlO) * kModalSlidePx;

    SpriteDrawCmd veil{};
    veil.x = 0.0f; veil.y = 0.0f;
    veil.w = kLogicalWidth; veil.h = kLogicalHeight;
    veil.color = {0.0f, 0.0f, 0.0f, 0.5f * pnlO};
    veil.depth = -260.0f;
    renderer_->Submit(veil);

    if (sprites_) {
        const ColorRGBA whitePnl{1.0f, 1.0f, 1.0f, pnlO};
        sprites_->DrawSprite("spr_world_map_menu", 0, 960.0f, 540.0f + slideY, 0.90f, 0.90f, 0.0f, whitePnl, -270.0f);
        sprites_->DrawSprite("spr_world_map_name", 0, 1005.0f, 570.0f + slideY, 1.80f, 1.80f, 0.0f, whitePnl, -274.0f);

        for (const auto& hs : kWorldMapHotspots) {
            const bool hov = !worldMapClosing_ &&
                             SpriteBounds(hs.sprite, hs.cx, hs.cy, hs.scale, hs.scale)
                                 .Contains(lastInput_.mouseX, lastInput_.mouseY);
            const bool unlocked = IsChapterAccessible(hs.mapId);
            ColorRGBA tint = unlocked
                ? (hov ? ColorRGBA{1.0f, 0.96f, 0.78f, 1.0f} : ColorRGBA::White())
                : ColorRGBA{0.55f, 0.55f, 0.60f, 0.78f};
            tint.a *= pnlO;
            sprites_->DrawSprite(hs.sprite, 0, hs.cx, hs.cy + slideY, hs.scale, hs.scale, 0.0f, tint, -272.0f);
        }

        // Center Delicious Town landmark button
        const bool townHov = !worldMapClosing_ &&
                             SpriteBounds("spr_world_map_btn", 975.0f, 380.0f, 1.8f, 1.8f)
                                 .Contains(lastInput_.mouseX, lastInput_.mouseY);
        ColorRGBA townTint = townHov ? ColorRGBA{1.0f, 0.96f, 0.78f, 1.0f} : ColorRGBA::White();
        townTint.a *= pnlO;
        sprites_->DrawSprite("spr_world_map_btn", 0, 975.0f, 380.0f + slideY, 1.8f, 1.8f, 0.0f,
                             townTint, -273.0f);

        // Original close button
        const bool closeHov = !worldMapClosing_ &&
                              SpriteBounds("spr_world_map_close_btn", 1580.0f, 130.0f, 1.8f, 1.8f)
                                  .Contains(lastInput_.mouseX, lastInput_.mouseY);
        ColorRGBA closeTint = closeHov ? ColorRGBA{1.0f, 0.92f, 0.72f, 1.0f} : ColorRGBA::White();
        closeTint.a *= pnlO;
        sprites_->DrawSprite("spr_world_map_close_btn", 0, 1580.0f, 130.0f + slideY, 1.8f, 1.8f, 0.0f,
                             closeTint, -280.0f);
    }
}

bool FvmGameApp::TickCampPortModal(const InputState& input) {
    if (!campPortModalOpen_) return false;
    if (campPortCloseCountdown_ > 0) {
        --campPortCloseCountdown_;
        if (campPortCloseCountdown_ <= 0) {
            const std::string targetMap = campPortPendingMapId_;
            campPortPendingMapId_.clear();
            campPortModalOpen_ = false;
            campPortClosing_ = false;
            if (!targetMap.empty()) {
                SelectMap(targetMap);
                EnterMap();
            }
        }
        return true;
    }

    if (GetUiAnimLevel() <= 0) {
        if (campPortClosing_) {
            campPortModalOpen_ = false;
            campPortClosing_ = false;
            campPortAnimProgress_ = 1.0f;
            return true;
        }
        campPortAnimProgress_ = 1.0f;
        campPortAnimElapsed_ = kModalOpenSec;
    } else {
        const float dur = campPortClosing_ ? kModalCloseSec : kModalOpenSec;
        campPortAnimElapsed_ += 1.0f / 60.0f;
        const float p = std::clamp(campPortAnimElapsed_ / dur, 0.0f, 1.0f);
        campPortAnimProgress_ = campPortClosing_ ? (1.0f - EaseOutCubic(p)) : EaseOutCubic(p);
        if (campPortClosing_) {
            if (p >= 1.0f) {
                campPortModalOpen_ = false;
                campPortClosing_ = false;
            }
            return true;
        }
    }

    if (input.lastKeyCode == kKeyEsc || input.rightPressed) {
        RequestCloseCampPortModal();
        if (audio_) audio_->PlaySfx("snd_button", 0.75f);
        return true;
    }
    if (!input.leftPressed) return true;

    // Close button: spr_camp_port_close_btn @(960+780, 540-480) @1.8
    if (SpriteBounds("spr_camp_port_close_btn", 1740.0f, 60.0f, 1.8f, 1.8f)
            .Contains(input.mouseX, input.mouseY)) {
        RequestCloseCampPortModal();
        if (audio_) audio_->PlaySfx("snd_button", 0.78f);
        return true;
    }
    // Desert Trip route: @(960-590, 540+110) = (370, 650) @1.8
    if (SpriteBounds("spr_camp_port_desert_btn", 370.0f, 650.0f, 1.8f, 1.8f)
            .Contains(input.mouseX, input.mouseY)) {
        StartCampPortRoute("desert_trip");
        return true;
    }
    // Snow Mountain route: @(720, 250) @1.8, Lv.20 unlock.
    if (SpriteBounds("spr_camp_port_snowymountain_btn", 720.0f, 250.0f, 1.8f, 1.8f)
            .Contains(input.mouseX, input.mouseY)) {
        const bool snowUnlocked =
            progression_.IsShowcaseUnlocked(saveData_, catalog_) || saveData_.playerLevel >= 20;
        if (snowUnlocked) {
            StartCampPortRoute("thunder_snowy");
        } else {
            if (audio_) audio_->PlaySfx("snd_button", 0.65f);
            ShowToast("达到20级以解锁此地图", 60);
        }
        return true;
    }
    // Locked future routes
    const char* lockBtns[2] = {
        "spr_camp_port_thundercity_btn",
        "spr_camp_port_wonderland_btn",
    };
    const float lockXs[2] = {1190.0f, 1500.0f};
    const float lockYs[2] = {580.0f, 310.0f};
    for (int i = 0; i < 2; ++i) {
        if (SpriteBounds(lockBtns[i], lockXs[i], lockYs[i], 1.8f, 1.8f)
                .Contains(input.mouseX, input.mouseY)) {
            if (audio_) audio_->PlaySfx("snd_button", 0.65f);
            ShowToast("暂未开放，敬请期待！", 60);
            return true;
        }
    }
    return true;
}

void FvmGameApp::RenderCampPortModal() {
    if (!campPortModalOpen_ || !sprites_) return;
    const float pnlO = (GetUiAnimLevel() >= 1) ? std::clamp(campPortAnimProgress_, 0.0f, 1.0f) : 1.0f;
    if (pnlO <= 0.004f) return;
    const float slideY = (1.0f - pnlO) * kModalSlidePx;
    const ColorRGBA whitePnl{1.0f, 1.0f, 1.0f, pnlO};

    if (renderer_) {
        SpriteDrawCmd veil{};
        veil.x = 0.0f; veil.y = 0.0f;
        veil.w = kLogicalWidth; veil.h = kLogicalHeight;
        veil.color = {0.0f, 0.0f, 0.0f, 0.5f * pnlO};
        veil.depth = -260.0f;
        renderer_->Submit(veil);
    }
    sprites_->DrawSprite("spr_camp_port_bg", 0, 960.0f, 540.0f + slideY, 1.0f, 1.0f, 0.0f, whitePnl, -270.0f);

    const bool desHov = !campPortClosing_ &&
                        SpriteBounds("spr_camp_port_desert_btn", 370.0f, 650.0f, 1.8f, 1.8f)
                            .Contains(lastInput_.mouseX, lastInput_.mouseY);
    sprites_->DrawSprite("spr_camp_port_desert_btn", desHov ? 1 : 0, 370.0f, 650.0f + slideY,
                         1.8f, 1.8f, 0.0f, whitePnl, -274.0f);

    const bool snowUnlocked =
        progression_.IsShowcaseUnlocked(saveData_, catalog_) || saveData_.playerLevel >= 20;
    const bool snowHov = !campPortClosing_ &&
                         SpriteBounds("spr_camp_port_snowymountain_btn", 720.0f, 250.0f, 1.8f, 1.8f)
                             .Contains(lastInput_.mouseX, lastInput_.mouseY);
    sprites_->DrawSprite("spr_camp_port_snowymountain_btn",
                         snowUnlocked && snowHov ? 1 : 0, 720.0f, 250.0f + slideY, 1.8f, 1.8f, 0.0f,
                         snowUnlocked ? whitePnl : ColorRGBA{0.6f, 0.6f, 0.6f, pnlO},
                         -274.0f);
    if (!snowUnlocked) {
        sprites_->DrawSprite("spr_camp_port_lock", 0, 720.0f, 250.0f + slideY, 1.8f, 1.8f, 0.0f,
                             whitePnl, -275.0f);
    }

    const char* lockBtns[2] = {
        "spr_camp_port_thundercity_btn",
        "spr_camp_port_wonderland_btn",
    };
    const float lockXs[2] = {1190.0f, 1500.0f};
    const float lockYs[2] = {580.0f, 310.0f};
    for (int i = 0; i < 2; ++i) {
        sprites_->DrawSprite(lockBtns[i], 0, lockXs[i], lockYs[i] + slideY, 1.8f, 1.8f, 0.0f,
                             {0.6f, 0.6f, 0.6f, pnlO}, -274.0f);
        sprites_->DrawSprite("spr_camp_port_lock", 0, lockXs[i], lockYs[i] + slideY, 1.8f, 1.8f, 0.0f,
                             whitePnl, -275.0f);
    }

    const bool clHov = !campPortClosing_ &&
                       SpriteBounds("spr_camp_port_close_btn", 1740.0f, 60.0f, 1.8f, 1.8f)
                           .Contains(lastInput_.mouseX, lastInput_.mouseY);
    sprites_->DrawSprite("spr_camp_port_close_btn", clHov ? 1 : 0, 1740.0f, 60.0f + slideY, 1.8f, 1.8f,
                         0.0f, whitePnl, -278.0f);
}

// ==================== Per-Frame Logic ====================

void FvmGameApp::Tick(const InputState& input, double currentFps, const std::string& deviceType) {
    if (!initialized_) return;
    ++appTick_;
    ++playerTotalTimeFrames_;
    progression_.SetPlayerTotalTimeFrames(saveData_, playerTotalTimeFrames_);
    currentFps_ = currentFps;
    deviceType_ = deviceType;
    lastInput_ = input;
    if (statusBannerTimer_ > 0) --statusBannerTimer_;
    if (roomFadeTicks_ > 0) --roomFadeTicks_;

    StepRoomTransition();
    if (roomTransMode_ == 1) {
        return;
    }

    // v3.2.0 anti-double-click guard after closing a quit/confirm dialog: swallow rapid
    // second clicks landing inside the confirm dialog area so they cannot penetrate into
    // underlying map bubbles or trigger a second quit.
    if (quitConfirmClickLockTicks_ > 0) {
        --quitConfirmClickLockTicks_;
        if (input.leftPressed &&
            Rect{715.0f, 391.0f, 490.0f, 297.0f}.Contains(input.mouseX, input.mouseY)) {
            return;
        }
    }

    if (input.lastKeyCode == kKeyF3) {
        showPerfBadge_ = !showPerfBadge_;
        ShowToast(showPerfBadge_ ? "已开启性能监控徽标" : "已隐藏性能监控徽标", 100);
        if (audio_) audio_->PlaySfx("snd_button", 0.75f);
    }

    // Modal overlays consume input cleanly before underlying room (v3.1.2: wheel never leaks into Ready Room pool)
    if (townPanels_.IsOpen()) {
        if (room_ == RoomId::Ready) StopReadyPoolScrollMomentum();
        SyncBattleBgmPauseState();
        townPanels_.Tick(input, appTick_);
        if (!townPanels_.IsOpen()) RefreshTaskTipMode();
        SyncBattleBgmPauseState();
        return;
    }
    if (islandNoticeOpen_) {
        TickIslandNotice(input);
        return;
    }
    if (worldMapModalOpen_) {
        TickWorldMapModal(input);
        return;
    }
    if (campPortModalOpen_) {
        TickCampPortModal(input);
        return;
    }

    switch (room_) {
        case RoomId::Menu:      TickMenu(input); break;
        case RoomId::Map:       TickMap(input); break;
        case RoomId::TowerCake: TickTowerCake(input); break;
        case RoomId::Ready:     TickReady(input); break;
        case RoomId::Battle:    TickBattle(input); break;
        default:                TickMenu(input); break;
    }
}

void FvmGameApp::TickMenu(const InputState& input) {
    if (TickPlayerHudButtons(input)) return;
    if (TryHandleTownBottomDockClick(input, 1710.0f, 1076.0f)) return;

    const Rect startBounds = SpriteBounds("spr_startgame_button", 1355.0f, 820.0f, 0.22f, 0.22f);
    const Rect worldMapBounds = SpriteBounds("spr_world_map_button", 1670.0f, 80.0f, 0.9f, 0.9f);
    const Rect labBtn = SpriteBounds("spr_laboratory_icon", 600.0f, 20.0f, 0.9f, 0.9f);

    if (input.leftPressed) {
        if (worldMapBounds.Contains(input.mouseX, input.mouseY)) {
            if (audio_) audio_->PlaySfx("snd_button", 0.85f);
            OpenWorldMapModalAnimated();
            if (initialized_) PersistSave();
            return;
        }
        if (startBounds.Contains(input.mouseX, input.mouseY)) {
            if (audio_) audio_->PlaySfx("snd_button", 0.85f);
            StartRoomTransition([this]() { EnterMap(); });
            return;
        }
        if (labBtn.Contains(input.mouseX, input.mouseY)) {
            if (audio_) audio_->PlaySfx("snd_button", 0.85f);
            if (initialized_) PersistSave();
            townPanels_.Open(TownPanelKind::Laboratory);
            return;
        }
        for (const auto& b : kTownBuildingHotspots) {
            if (!Rect{b.x, b.y, b.w, b.h}.Contains(input.mouseX, input.mouseY)) continue;
            if (b.action == 0 && !IsChapterAccessible("tower_cake")) {
                if (audio_) audio_->PlaySfx("snd_button", 0.65f);
                ShowToast("达到 Lv.8 解锁【魔塔蛋糕】", 145);
                return;
            }
            if (audio_) audio_->PlaySfx("snd_button", 0.85f);
            if (initialized_) PersistSave();
            if (b.action == 0) {
                StartRoomTransition([this]() { EnterTowerCake(); });
            } else if (b.action == 1) {
                townPanels_.Open(TownPanelKind::Craft, inspectedCardId_);
            } else if (b.action == 2) {
                townPanels_.Open(TownPanelKind::Shop, inspectedCardId_);
            } else if (b.action == 3) {
                townPanels_.Open(TownPanelKind::InfoIsland, inspectedCardId_);
            } else if (b.action == 4) {
                townPanels_.Open(TownPanelKind::Package, inspectedCardId_);
            } else {
                townPanels_.Open(TownPanelKind::Task, inspectedCardId_);
            }
            return;
        }
    }

    if (input.lastKeyCode == kKeyEnter) {
        if (audio_) audio_->PlaySfx("snd_button", 0.85f);
        StartRoomTransition([this]() { EnterMap(); });
    }
}

void FvmGameApp::TickMap(const InputState& input) {
    if (TickPlayerHudButtons(input)) return;
    if (TryHandleTownBottomDockClick(input, 1710.0f, 1076.0f)) return;

    const Rect worldMapBounds = SpriteBounds("spr_world_map_button", 1670.0f, 80.0f, 0.9f, 0.9f);
    const Rect labBtn = SpriteBounds("spr_laboratory_icon", 600.0f, 20.0f, 0.9f, 0.9f);

    if (input.rightPressed || input.lastKeyCode == kKeyEsc) {
        if (audio_) audio_->PlaySfx("snd_button", 0.8f);
        StartRoomTransition([this]() { EnterMenu(); });
        return;
    }

    // Track hover node on pointer move
    for (size_t i = 0; i < activeMapNodes_.size(); ++i) {
        const auto& n = activeMapNodes_[i];
        const float dx = input.mouseX - n.buttonX;
        const float dy = input.mouseY - n.buttonY;
        if ((dx * dx + dy * dy) <= (72.0f * 72.0f)) {
            selectedNodeIdx_ = static_cast<int>(i);
            break;
        }
    }

    if (!input.leftPressed) return;

    if (worldMapBounds.Contains(input.mouseX, input.mouseY)) {
        if (audio_) audio_->PlaySfx("snd_button", 0.85f);
        OpenWorldMapModalAnimated();
        if (initialized_) PersistSave();
        return;
    }
    if (labBtn.Contains(input.mouseX, input.mouseY)) {
        if (audio_) audio_->PlaySfx("snd_button", 0.85f);
        if (initialized_) PersistSave();
        townPanels_.Open(TownPanelKind::Laboratory);
        return;
    }

    // 1-tap direct entry into Ready Room (or special map node action)
    const bool sandboxAll = progression_.IsShowcaseUnlocked(saveData_, catalog_);
    for (size_t i = 0; i < activeMapNodes_.size(); ++i) {
        const auto& n = activeMapNodes_[i];
        const float dx = input.mouseX - n.buttonX;
        const float dy = input.mouseY - n.buttonY;
        if ((dx * dx + dy * dy) <= (75.0f * 75.0f)) {
            selectedNodeIdx_ = static_cast<int>(i);

            if (n.id == "tower_cake") {
                if (!IsChapterAccessible("tower_cake")) {
                    if (audio_) audio_->PlaySfx("snd_button", 0.65f);
                    ShowToast("达到 Lv." + std::to_string(std::max(8, n.playerLevelRequire)) + " 解锁【魔塔蛋糕】", 140);
                    return;
                }
                if (audio_) audio_->PlaySfx("snd_button", 0.88f);
                StartRoomTransition([this]() { EnterTowerCake(); });
                return;
            }
            if (n.id == "camp_shop") {
                if (audio_) audio_->PlaySfx("snd_button", 0.85f);
                if (initialized_) PersistSave();
                townPanels_.Open(TownPanelKind::CampShop);
                return;
            }
            if (n.id == "camp_port") {
                if (audio_) audio_->PlaySfx("snd_button", 0.85f);
                saveData_.pcMeta["camp_port_tip_done"] = "1";
                campPortCloseCountdown_ = 0;
                campPortPendingMapId_.clear();
                OpenCampPortModalAnimated();
                if (initialized_) PersistSave();
                return;
            }

            const bool unlocked = sandboxAll ||
                                  progression_.IsLevelNodeUnlocked(saveData_, currentMapId_, n.id, catalog_);
            if (!unlocked) {
                if (audio_) audio_->PlaySfx("snd_button", 0.65f);
                if (n.playerLevelRequire > 80) {
                    ShowToast("暂未开放，敬请期待！", 140);
                } else if (saveData_.playerLevel < n.playerLevelRequire) {
                    ShowToast("达到 Lv." + std::to_string(n.playerLevelRequire) + " 解锁此关", 140);
                } else {
                    ShowToast("请先完成前置关卡以解锁此关", 140);
                }
                return;
            }

            returnToTowerCake_ = false;
            if (audio_) audio_->PlaySfx("snd_button", 0.85f);
            StartRoomTransition([this]() { EnterReadyRoom(); });
            return;
        }
    }
}

void FvmGameApp::TickTowerCake(const InputState& input) {
    const int totalPages = std::max(1, (static_cast<int>(towerNodes_.size()) + 14) / 15);
    towerPage_ = std::clamp(towerPage_, 1, totalPages);

    if (towerConfirmOpen_) {
        if (input.rightPressed || input.lastKeyCode == kKeyEsc) {
            towerConfirmOpen_ = false;
            if (audio_) audio_->PlaySfx("snd_button", 0.75f);
            return;
        }
        if (!input.leftPressed) return;
        const Rect confirmR{960.0f - 80.0f - 55.0f, 540.0f + 70.0f - 20.0f, 110.0f, 40.0f};
        const Rect cancelR{960.0f + 80.0f - 55.0f, 540.0f + 70.0f - 20.0f, 110.0f, 40.0f};
        if (confirmR.Contains(input.mouseX, input.mouseY)) {
            towerConfirmOpen_ = false;
            quitConfirmClickLockTicks_ = 12;
            returnToTowerCake_ = true;
            if (audio_) audio_->PlaySfx("snd_button", 0.90f);
            StartRoomTransition([this]() { EnterReadyRoom(); });
        } else if (cancelR.Contains(input.mouseX, input.mouseY)) {
            towerConfirmOpen_ = false;
            quitConfirmClickLockTicks_ = 12;
            if (audio_) audio_->PlaySfx("snd_button", 0.75f);
        }
        return;
    }

    if (input.rightPressed || input.lastKeyCode == kKeyEsc) {
        if (audio_) audio_->PlaySfx("snd_button", 0.8f);
        StartRoomTransition([this]() { EnterMap(); });
        return;
    }

    if (std::abs(input.wheelDeltaY) > 0.1f) {
        towerPage_ = std::clamp(towerPage_ + (input.wheelDeltaY < 0.0f ? 1 : -1), 1, totalPages);
    }

    if (!input.leftPressed) return;

    // Close button at (1786, 68)
    if (Rect{1746.0f, 28.0f, 80.0f, 80.0f}.Contains(input.mouseX, input.mouseY)) {
        if (audio_) audio_->PlaySfx("snd_button", 0.8f);
        StartRoomTransition([this]() { EnterMap(); });
        return;
    }

    // Pagination buttons at y = 1035: min (226), prev (281), next (371), max (426)
    if (Rect{194.0f, 1002.0f, 60.0f, 64.0f}.Contains(input.mouseX, input.mouseY)) {
        towerPage_ = 1;
        if (audio_) audio_->PlaySfx("snd_button", 0.78f);
        return;
    }
    if (Rect{255.0f, 1002.0f, 52.0f, 64.0f}.Contains(input.mouseX, input.mouseY)) {
        towerPage_ = std::max(1, towerPage_ - 1);
        if (audio_) audio_->PlaySfx("snd_button", 0.78f);
        return;
    }
    if (Rect{345.0f, 1002.0f, 52.0f, 64.0f}.Contains(input.mouseX, input.mouseY)) {
        towerPage_ = std::min(totalPages, towerPage_ + 1);
        if (audio_) audio_->PlaySfx("snd_button", 0.78f);
        return;
    }
    if (Rect{398.0f, 1002.0f, 60.0f, 64.0f}.Contains(input.mouseX, input.mouseY)) {
        towerPage_ = totalPages;
        if (audio_) audio_->PlaySfx("snd_button", 0.78f);
        return;
    }

    // 15 stage buttons on active page (x = 328, y = 978 - 56 * i)
    for (int i = 0; i < 15; ++i) {
        const int idx = (towerPage_ - 1) * 15 + i;
        if (idx >= static_cast<int>(towerNodes_.size())) break;
        const float by = 978.0f - static_cast<float>(i) * 56.0f;
        if (Rect{148.0f, by - 27.0f, 360.0f, 54.0f}.Contains(input.mouseX, input.mouseY)) {
            towerSelectedIdx_ = idx;
            RefreshTowerSelectionPreview();
            if (audio_) audio_->PlaySfx("snd_button", 0.82f);
            return;
        }
    }

    // Start Climb button at (1584, 1004)
    if (Rect{1436.0f, 954.0f, 296.0f, 100.0f}.Contains(input.mouseX, input.mouseY)) {
        if (audio_) audio_->PlaySfx("snd_button", 0.90f);
        // Upstream obj_tower_cake_start_btn/Mouse_4.gml:3: only show high-difficulty confirm on
        // tower_cake_35_2 at difficulty >= 3 when tower_cake_35_2 has not yet been cleared.
        const int difficulty = progression_.GetGameDifficulty(saveData_);
        const bool needTowerConfirm =
            difficulty >= 3 &&
            towerSelectedIdx_ >= 0 &&
            towerSelectedIdx_ < static_cast<int>(towerNodes_.size()) &&
            towerNodes_[static_cast<size_t>(towerSelectedIdx_)].id == "tower_cake_35_2" &&
            saveData_.clearedLevels.count("tower_cake_35_2") == 0;
        if (needTowerConfirm) {
            towerConfirmOpen_ = true;
            return;
        }
        returnToTowerCake_ = true;
        StartRoomTransition([this]() { EnterReadyRoom(); });
        return;
    }
}

void FvmGameApp::TickReady(const InputState& input) {
    prevReadyPoolScrollY_ = readyPoolScrollY_;
    const bool enableFlyingCards = (GetUiAnimLevel() >= 2);
    if (!enableFlyingCards) {
        flyingCards_.clear();
    } else {
        // Advance flying card animations
        for (auto& fc : flyingCards_) {
            ++fc.age;
        }
        flyingCards_.erase(
            std::remove_if(flyingCards_.begin(), flyingCards_.end(),
                           [](const FlyingCardAnim& f) { return f.age >= f.duration; }),
            flyingCards_.end());
    }

    // Advance start-battle button press animation
    if (battleStartAnimTicks_ > 0) {
        ++battleStartAnimTicks_;
        if (battleStartAnimTicks_ >= 12) {
            StartRoomTransition([this]() { StartBattle(true); });
        }
        return;
    }

    const int totalPoolRows = std::max(kReadyPoolVisibleRows,
                                       (static_cast<int>(availableCardPool_.size()) + kReadyPoolCols - 1) / kReadyPoolCols);
    const float maxPoolScroll = std::max(0.0f, static_cast<float>(totalPoolRows - kReadyPoolVisibleRows) * kReadyPoolStepY);
    const Rect poolViewport{826.0f, kReadyPoolClipTop, 944.0f, kReadyPoolClipBottom - kReadyPoolClipTop};
    const int maxDeckSlots = std::clamp(progression_.GetMaxDeckSlots(saveData_), 1,
                                        ProgressionSystem::kAbsoluteMaxDeckSlots);

    if (enemyPreviewModalOpen_) {
        StopReadyPoolScrollMomentum();
        if (input.rightPressed || input.lastKeyCode == kKeyEsc) {
            enemyPreviewModalOpen_ = false;
            if (audio_) audio_->PlaySfx("snd_button", 0.75f);
            return;
        }
        if (std::abs(input.wheelDeltaY) > 0.1f) {
            const int perPage = 30;
            const int pages = std::max(1, (static_cast<int>(levelEnemyIds_.size()) + perPage - 1) / perPage);
            if (pages > 1) {
                readyPreviewPage_ = std::clamp(readyPreviewPage_ + (input.wheelDeltaY < 0.0f ? 1 : -1), 0, pages - 1);
            }
            return;
        }
        if (input.leftPressed) {
            if (SpriteBounds("spr_closemenu_btn", 1830.0f, 64.0f, 1.4f, 1.4f)
                    .Contains(input.mouseX, input.mouseY)) {
                enemyPreviewModalOpen_ = false;
                if (audio_) audio_->PlaySfx("snd_button", 0.75f);
            }
        }
        return;
    }

    if (readyGuideConfirmOpen_) {
        StopReadyPoolScrollMomentum();
        if (input.rightPressed || input.lastKeyCode == kKeyEsc) {
            readyGuideConfirmOpen_ = false;
            if (audio_) audio_->PlaySfx("snd_button", 0.75f);
            return;
        }
        if (!input.leftPressed) return;
        const Rect confirmR{960.0f - 80.0f - 55.0f, 540.0f + 70.0f - 20.0f, 110.0f, 40.0f};
        const Rect cancelR{960.0f + 80.0f - 55.0f, 540.0f + 70.0f - 20.0f, 110.0f, 40.0f};
        if (confirmR.Contains(input.mouseX, input.mouseY)) {
            readyGuideConfirmOpen_ = false;
            quitConfirmClickLockTicks_ = 12;
            battleStartAnimTicks_ = 1;
            if (audio_) audio_->PlaySfx("snd_button", 0.90f);
        } else if (cancelR.Contains(input.mouseX, input.mouseY)) {
            readyGuideConfirmOpen_ = false;
            quitConfirmClickLockTicks_ = 12;
            if (audio_) audio_->PlaySfx("snd_button", 0.75f);
        }
        return;
    }

    if (readyQuitConfirmOpen_) {
        StopReadyPoolScrollMomentum();
        if (input.rightPressed || input.lastKeyCode == kKeyEsc) {
            readyQuitConfirmOpen_ = false;
            if (audio_) audio_->PlaySfx("snd_button", 0.75f);
            return;
        }
        if (!input.leftPressed) return;
        const Rect confirmR{960.0f - 80.0f - 55.0f, 540.0f + 70.0f - 20.0f, 110.0f, 40.0f};
        const Rect cancelR{960.0f + 80.0f - 55.0f, 540.0f + 70.0f - 20.0f, 110.0f, 40.0f};
        if (confirmR.Contains(input.mouseX, input.mouseY)) {
            readyQuitConfirmOpen_ = false;
            quitConfirmClickLockTicks_ = 12;
            if (audio_) audio_->PlaySfx("snd_button", 0.80f);
            StartRoomTransition([this]() {
                if (isCustomLabBattle_) {
                    EnterMenu();
                    townPanels_.Open(TownPanelKind::Laboratory);
                } else if (returnToTowerCake_) {
                    EnterTowerCake();
                } else {
                    EnterMap();
                }
            });
        } else if (cancelR.Contains(input.mouseX, input.mouseY)) {
            readyQuitConfirmOpen_ = false;
            quitConfirmClickLockTicks_ = 12;
            if (audio_) audio_->PlaySfx("snd_button", 0.75f);
        }
        return;
    }

    // Right-click on a multi-shape candidate pool card cycles its unlocked evolution shape;
    // right-click elsewhere or pressing ESC opens obj_quit_confirm (upstream obj_readyroom_manager/Step_0.gml:9-23).
    if (input.rightPressed) {
        if (poolViewport.Contains(input.mouseX, input.mouseY)) {
            bool handledShapeToggle = false;
            for (size_t i = 0; i < availableCardPool_.size(); ++i) {
                const int col = static_cast<int>(i) % kReadyPoolCols;
                const int row = static_cast<int>(i) / kReadyPoolCols;
                const float px = kReadyPoolStartX + static_cast<float>(col) * kReadyPoolStepX;
                const float py = kReadyPoolStartY + static_cast<float>(row) * kReadyPoolStepY - readyPoolScrollY_;
                if (py < kReadyPoolClipTop || py > kReadyPoolClipBottom) continue;
                if (!Rect{px - 40.0f, py - 46.0f, 80.0f, 92.0f}.Contains(input.mouseX, input.mouseY)) continue;
                const std::string& cid = availableCardPool_[i];
                int star = 0, shape = 0, maxShape = 0;
                QuerySavedCardStarShape(cid, star, shape, maxShape);
                if (maxShape > 0) {
                    inspectedCardId_ = cid;
                    handledShapeToggle = true;
                    const int nextSh = (shape + 1) % (maxShape + 1);
                    if (progression_.EvolveCardShape(saveData_, cid, nextSh, catalog_)) {
                        PersistSave();
                        if (audio_) audio_->PlaySfx("snd_button", 0.85f);
                        if (const CardDef* cdef = catalog_.FindCard(cid)) {
                            ShowToast("已切换出战形态：" + cdef->GetShape(nextSh).name, 85);
                        }
                    }
                }
                break;
            }
            if (handledShapeToggle) return;
        }
        StopReadyPoolScrollMomentum();
        readyQuitConfirmOpen_ = true;
        if (audio_) audio_->PlaySfx("snd_button", 0.75f);
        return;
    }

    if (input.lastKeyCode == kKeyEsc) {
        StopReadyPoolScrollMomentum();
        readyQuitConfirmOpen_ = true;
        if (audio_) audio_->PlaySfx("snd_button", 0.75f);
        return;
    }

    // Town Bottom Dock is also live inside Ready Room.
    if (TryHandleTownBottomDockClick(input, 1715.0f, 1076.0f)) return;

    // ---- Scrollable 84-Card Pool (Mouse-wheel + Touch-drag + Draggable Scrollbar) ----
    const Rect sbTrackHit{1762.0f, 302.0f, 40.0f, 372.0f};
    bool suppressPoolTap = false;

    if (maxPoolScroll > 0.5f) {
        if (std::abs(input.wheelDeltaY) > 0.01f) {
            readyPoolScrollTargetY_ = std::clamp(readyPoolScrollTargetY_ - input.wheelDeltaY * 72.0f,
                                                 0.0f, maxPoolScroll);
        }
        if (input.leftPressed) {
            if (sbTrackHit.Contains(input.mouseX, input.mouseY)) {
                readyScrollbarDragging_ = true;
                const float t = std::clamp((input.mouseY - 310.0f) / 356.0f, 0.0f, 1.0f);
                readyPoolScrollTargetY_ = readyPoolScrollY_ = t * maxPoolScroll;
                suppressPoolTap = true;
            } else if (poolViewport.Contains(input.mouseX, input.mouseY)) {
                readyDragStartX_ = input.mouseX;
                readyDragStartY_ = input.mouseY;
                readyDragStartScrollY_ = readyPoolScrollY_;
                readyPoolTouchDragging_ = false;
            }
        }
        if (input.leftHeld) {
            if (readyScrollbarDragging_) {
                const float t = std::clamp((input.mouseY - 310.0f) / 356.0f, 0.0f, 1.0f);
                readyPoolScrollTargetY_ = readyPoolScrollY_ = t * maxPoolScroll;
                suppressPoolTap = true;
            } else if (poolViewport.Contains(readyDragStartX_, readyDragStartY_)) {
                const float dy = input.mouseY - readyDragStartY_;
                if (std::abs(dy) > 13.0f) {
                    readyPoolTouchDragging_ = true;
                }
                if (readyPoolTouchDragging_) {
                    readyPoolScrollTargetY_ = readyPoolScrollY_ =
                        std::clamp(readyDragStartScrollY_ - dy, 0.0f, maxPoolScroll);
                    suppressPoolTap = true;
                }
            }
        }
        if (input.leftReleased) {
            if (readyScrollbarDragging_ || readyPoolTouchDragging_) {
                suppressPoolTap = true;
            }
            readyScrollbarDragging_ = false;
            readyPoolTouchDragging_ = false;
            readyDragStartX_ = -9999.0f;
            readyDragStartY_ = -9999.0f;
        }
        readyPoolScrollY_ += (readyPoolScrollTargetY_ - readyPoolScrollY_) * 0.32f;
        if (std::abs(readyPoolScrollTargetY_ - readyPoolScrollY_) < 0.4f) {
            readyPoolScrollY_ = readyPoolScrollTargetY_;
        }
    } else {
        readyPoolScrollY_ = 0.0f;
        readyPoolScrollTargetY_ = 0.0f;
    }

    // Hover card inspection over visible pool & deck (+ upstream Step_0.gml:43-102 hotkey card-to-slot!)
    int hoveredPoolIndex = -1;
    float hoveredPoolX = 0.0f;
    float hoveredPoolY = 0.0f;
    if (!readyPoolTouchDragging_ && !readyScrollbarDragging_) {
        if (poolViewport.Contains(input.mouseX, input.mouseY)) {
            for (size_t i = 0; i < availableCardPool_.size(); ++i) {
                const int col = static_cast<int>(i) % kReadyPoolCols;
                const int row = static_cast<int>(i) / kReadyPoolCols;
                const float cx = kReadyPoolStartX + static_cast<float>(col) * kReadyPoolStepX;
                const float cy = kReadyPoolStartY + static_cast<float>(row) * kReadyPoolStepY - readyPoolScrollY_;
                if (cy < kReadyPoolClipTop || cy > kReadyPoolClipBottom) continue;
                if (Rect{cx - 40.0f, cy - 46.0f, 80.0f, 92.0f}.Contains(input.mouseX, input.mouseY)) {
                    inspectedCardId_ = availableCardPool_[i];
                    hoveredPoolIndex = static_cast<int>(i);
                    hoveredPoolX = cx;
                    hoveredPoolY = cy;
                    break;
                }
            }
        }
        for (int vis = 0; vis < kReadyVisibleDeckCols; ++vis) {
            const int slotIdx = deckFirstVisibleSlot_ + vis;
            if (slotIdx >= static_cast<int>(selectedDeckIds_.size())) break;
            const float cx = kReadyDeckStartX + static_cast<float>(vis) * kReadyDeckStepX;
            if (Rect{cx - 38.0f, kReadyDeckY - 46.0f, 76.0f, 92.0f}.Contains(input.mouseX, input.mouseY)) {
                inspectedCardId_ = selectedDeckIds_[static_cast<size_t>(slotIdx)];
                break;
            }
        }
    }

    if (hoveredPoolIndex >= 0 && input.lastKeyCode > 0) {
        const int hotSlot = MatchPressedSlotHotkey(input.lastKeyCode, maxDeckSlots);
        if (hotSlot >= 0) {
            const std::string cid = availableCardPool_[static_cast<size_t>(hoveredPoolIndex)];
            int star = 0, shape = 0, maxShape = 0;
            QuerySavedCardStarShape(cid, star, shape, maxShape);

            auto existingIt = std::find(selectedDeckIds_.begin(), selectedDeckIds_.end(), cid);
            int destSlot = hotSlot;
            if (existingIt != selectedDeckIds_.end()) {
                const int oldSlot = static_cast<int>(existingIt - selectedDeckIds_.begin());
                if (oldSlot != hotSlot) {
                    if (hotSlot < static_cast<int>(selectedDeckIds_.size())) {
                        std::swap(selectedDeckIds_[static_cast<size_t>(oldSlot)],
                                  selectedDeckIds_[static_cast<size_t>(hotSlot)]);
                        destSlot = hotSlot;
                    } else {
                        selectedDeckIds_.erase(existingIt);
                        selectedDeckIds_.push_back(cid);
                        destSlot = static_cast<int>(selectedDeckIds_.size()) - 1;
                    }
                } else {
                    destSlot = oldSlot;
                }
            } else if (hotSlot < static_cast<int>(selectedDeckIds_.size())) {
                const std::string oldCid = selectedDeckIds_[static_cast<size_t>(hotSlot)];
                selectedDeckIds_[static_cast<size_t>(hotSlot)] = cid;
                destSlot = hotSlot;
                const int hotPage = (destSlot >= 11) ? 10 : 0;
                deckFirstVisibleSlot_ = hotPage;
                if (enableFlyingCards) {
                    auto pit = std::find(availableCardPool_.begin(), availableCardPool_.end(), oldCid);
                    if (pit != availableCardPool_.end()) {
                        const int pidx = static_cast<int>(pit - availableCardPool_.begin());
                        int oStar = 0, oShape = 0, oMax = 0;
                        QuerySavedCardStarShape(oldCid, oStar, oShape, oMax);
                        const int vis = std::clamp(destSlot - deckFirstVisibleSlot_, 0, kReadyVisibleDeckCols - 1);
                        FlyingCardAnim ret{};
                        ret.cardId = oldCid;
                        ret.star = oStar;
                        ret.shape = oShape;
                        ret.startX = kReadyDeckStartX + static_cast<float>(vis) * kReadyDeckStepX;
                        ret.startY = kReadyDeckY;
                        ret.targetX = kReadyPoolStartX + static_cast<float>(pidx % kReadyPoolCols) * kReadyPoolStepX;
                        ret.targetY = std::clamp(
                            kReadyPoolStartY + static_cast<float>(pidx / kReadyPoolCols) * kReadyPoolStepY - readyPoolScrollY_,
                            kReadyPoolClipTop + 30.0f, kReadyPoolClipBottom - 30.0f);
                        ret.toDeck = false;
                        flyingCards_.push_back(ret);
                    }
                }
            } else if (static_cast<int>(selectedDeckIds_.size()) < maxDeckSlots) {
                selectedDeckIds_.push_back(cid);
                destSlot = static_cast<int>(selectedDeckIds_.size()) - 1;
            }
            deckFirstVisibleSlot_ = (destSlot >= 11) ? 10 : 0;
            if (enableFlyingCards) {
                const int vis = std::clamp(destSlot - deckFirstVisibleSlot_, 0, kReadyVisibleDeckCols - 1);
                FlyingCardAnim fc{};
                fc.cardId = cid;
                fc.star = star;
                fc.shape = shape;
                fc.startX = hoveredPoolX;
                fc.startY = hoveredPoolY;
                fc.targetX = kReadyDeckStartX + static_cast<float>(vis) * kReadyDeckStepX;
                fc.targetY = kReadyDeckY;
                fc.toDeck = true;
                fc.destSlot = destSlot;
                flyingCards_.push_back(fc);
            }
            if (audio_) audio_->PlaySfx("snd_button", 0.85f);
            return;
        }
    }

    if (!input.leftPressed || suppressPoolTap) return;

    // Magnifying glass / Map Preview -> Enemy & BOSS Lineup Modal
    const Rect previewBtn = SpriteBounds("spr_ready_room_preview_btn", 735.0f, 455.0f, 1.0f, 1.0f);
    const Rect mapPreviewBox{136.0f, 95.0f, 634.0f, 398.0f};
    if (previewBtn.Contains(input.mouseX, input.mouseY) || mapPreviewBox.Contains(input.mouseX, input.mouseY)) {
        StopReadyPoolScrollMomentum();
        enemyPreviewModalOpen_ = true;
        readyPreviewPage_ = 0;
        if (audio_) audio_->PlaySfx("snd_button", 0.8f);
        return;
    }

    // Authentic Battle Start Button at (1680, 820) scale 1.8 (upstream obj_battlestart_button/Mouse_4.gml:9-34)
    const Rect startBtn = SpriteBounds("spr_battlestart_button", 1680.0f, 820.0f, 1.8f, 1.8f);
    if (startBtn.Contains(input.mouseX, input.mouseY)) {
        if (selectedDeckIds_.empty()) {
            ShowToast("请至少选择 1 张防御卡再开始战斗！", 120);
            if (audio_) audio_->PlaySfx("snd_button", 0.7f);
            return;
        }
        if (!isCustomLabBattle_) {
            if (activeBattleNode_.id == "aloe_dune_night" &&
                std::find(selectedDeckIds_.begin(), selectedDeckIds_.end(), "parsnip_salad") == selectedDeckIds_.end()) {
                StopReadyPoolScrollMomentum();
                readyGuideConfirmBody_ = "你没有携带防风草沙拉，\n确定要继续吗？";
                readyGuideConfirmOpen_ = true;
                if (audio_) audio_->PlaySfx("snd_button", 0.85f);
                return;
            }
            if (activeBattleNode_.id == "hippophae_oasis" &&
                std::find(selectedDeckIds_.begin(), selectedDeckIds_.end(), "ventilation_fan") == selectedDeckIds_.end()) {
                StopReadyPoolScrollMomentum();
                readyGuideConfirmBody_ = "你没有携带换气扇，\n确定要继续吗？";
                readyGuideConfirmOpen_ = true;
                if (audio_) audio_->PlaySfx("snd_button", 0.85f);
                return;
            }
        }
        battleStartAnimTicks_ = 1;
        if (audio_) audio_->PlaySfx("snd_button", 0.9f);
        return;
    }

    // Mirrored deck paging arrows (previous top y=105, next bottom y=155): 11 slots per page,
    // overlapping on slot index 10 (page 1: 0..10, page 2: 10..20).
    const Rect prevPageR = SpriteBounds("spr_ready_room_slot_btn", 1777.0f, 105.0f, 1.8f, 1.8f);
    const Rect nextPageR = SpriteBounds("spr_ready_room_slot_btn", 1777.0f, 155.0f, 1.8f, 1.8f);
    if (prevPageR.Contains(input.mouseX, input.mouseY)) {
        deckFirstVisibleSlot_ = (deckFirstVisibleSlot_ >= 10) ? (deckFirstVisibleSlot_ - 10) : 10;
        if (audio_) audio_->PlaySfx("snd_button", 0.75f);
        return;
    }
    if (nextPageR.Contains(input.mouseX, input.mouseY)) {
        deckFirstVisibleSlot_ = (deckFirstVisibleSlot_ < 10) ? (deckFirstVisibleSlot_ + 10) : 0;
        if (audio_) audio_->PlaySfx("snd_button", 0.75f);
        return;
    }

    // 6 authentic custom deck buttons (all enabled).
    const char* presetSprs[6] = {
        "spr_deck_select_btn_1", "spr_deck_select_btn_2", "spr_deck_select_btn_3",
        "spr_deck_select_btn_4", "spr_deck_select_btn_5", "spr_deck_select_btn_6"
    };
    for (int p = 1; p <= 6; ++p) {
        const float px = 1055.0f + 79.0f * static_cast<float>(p);
        if (!SpriteBounds(presetSprs[p - 1], px, 227.0f, 0.45f, 0.45f)
                 .Contains(input.mouseX, input.mouseY)) {
            continue;
        }
        activePresetTab_ = p;
        std::vector<std::string> rawLoaded = progression_.LoadCustomDeckSlot(saveData_, p - 1);
        std::vector<std::string> loaded;
        for (const auto& cid : rawLoaded) {
            if (static_cast<int>(loaded.size()) >= maxDeckSlots) break;
            if (std::find(availableCardPool_.begin(), availableCardPool_.end(), cid) != availableCardPool_.end() &&
                std::find(loaded.begin(), loaded.end(), cid) == loaded.end()) {
                loaded.push_back(cid);
            }
        }
        // Respect empty custom preset slots: NEVER inject BuildDefaultDeckForLevel or overwrite slot!
        selectedDeckIds_ = loaded;
        deckFirstVisibleSlot_ = 0;
        flyingCards_.clear();
        if (!selectedDeckIds_.empty()) {
            inspectedCardId_ = selectedDeckIds_.front();
        }
        if (audio_) audio_->PlaySfx("snd_button", 0.80f);
        if (loaded.empty()) {
            ShowToast("预设卡组 " + std::to_string(p) + " 为空", 90);
        } else {
            ShowToast("已加载自定义编队：" + std::to_string(p), 90);
        }
        return;
    }

    // Save Deck button (1657, 225)
    if (SpriteBounds("spr_deck_save_btn", 1657.0f, 225.0f, 0.85f, 0.85f)
            .Contains(input.mouseX, input.mouseY)) {
        const int slotIdx = std::clamp(activePresetTab_ - 1, 0, 5);
        progression_.SaveCustomDeckSlot(saveData_, slotIdx, selectedDeckIds_,
                                        "卡组" + std::to_string(slotIdx + 1));
        saveData_.activeDeck = selectedDeckIds_;
        PersistSave();
        if (audio_) audio_->PlaySfx("snd_button", 0.8f);
        ShowToast("卡组已保存", 60);
        return;
    }

    // Clear Deck button (1762, 225)
    if (SpriteBounds("spr_deck_clear_btn", 1762.0f, 225.0f, 0.85f, 0.85f)
            .Contains(input.mouseX, input.mouseY)) {
        if (!selectedDeckIds_.empty()) {
            if (enableFlyingCards) {
                for (int vis = 0; vis < kReadyVisibleDeckCols; ++vis) {
                    const int slotIdx = deckFirstVisibleSlot_ + vis;
                    if (slotIdx >= static_cast<int>(selectedDeckIds_.size()) || slotIdx > 20) break;
                    const std::string& cid = selectedDeckIds_[static_cast<size_t>(slotIdx)];
                    auto pit = std::find(availableCardPool_.begin(), availableCardPool_.end(), cid);
                    if (pit == availableCardPool_.end()) continue;
                    const int idx = static_cast<int>(pit - availableCardPool_.begin());
                    int star = 0, shape = 0, maxShape = 0;
                    QuerySavedCardStarShape(cid, star, shape, maxShape);
                    FlyingCardAnim fc{};
                    fc.cardId = cid;
                    fc.star = star;
                    fc.shape = shape;
                    fc.startX = kReadyDeckStartX + static_cast<float>(vis) * kReadyDeckStepX;
                    fc.startY = kReadyDeckY;
                    fc.targetX = kReadyPoolStartX + static_cast<float>(idx % kReadyPoolCols) * kReadyPoolStepX;
                    fc.targetY = std::clamp(
                        kReadyPoolStartY + static_cast<float>(idx / kReadyPoolCols) * kReadyPoolStepY - readyPoolScrollY_,
                        kReadyPoolClipTop + 30.0f, kReadyPoolClipBottom - 30.0f);
                    fc.toDeck = false;
                    flyingCards_.push_back(fc);
                }
            }
            selectedDeckIds_.clear();
            deckFirstVisibleSlot_ = 0;
            if (audio_) audio_->PlaySfx("snd_card_lift", 0.75f);
        }
        return;
    }

    // Clicking a card in the top Selected Deck removes it.
    for (int vis = 0; vis < kReadyVisibleDeckCols; ++vis) {
        const int slotIdx = deckFirstVisibleSlot_ + vis;
        if (slotIdx >= static_cast<int>(selectedDeckIds_.size())) break;
        const float sx = kReadyDeckStartX + static_cast<float>(vis) * kReadyDeckStepX;
        if (Rect{sx - 38.0f, kReadyDeckY - 46.0f, 76.0f, 92.0f}.Contains(input.mouseX, input.mouseY)) {
            const std::string cid = selectedDeckIds_[static_cast<size_t>(slotIdx)];
            inspectedCardId_ = cid;
            selectedDeckIds_.erase(selectedDeckIds_.begin() + slotIdx);
            auto pit = std::find(availableCardPool_.begin(), availableCardPool_.end(), cid);
            if (enableFlyingCards && pit != availableCardPool_.end()) {
                const int idx = static_cast<int>(pit - availableCardPool_.begin());
                int star = 0, shape = 0, maxShape = 0;
                QuerySavedCardStarShape(cid, star, shape, maxShape);
                FlyingCardAnim fc{};
                fc.cardId = cid;
                fc.star = star;
                fc.shape = shape;
                fc.startX = sx;
                fc.startY = kReadyDeckY;
                fc.targetX = kReadyPoolStartX + static_cast<float>(idx % kReadyPoolCols) * kReadyPoolStepX;
                fc.targetY = std::clamp(
                    kReadyPoolStartY + static_cast<float>(idx / kReadyPoolCols) * kReadyPoolStepY - readyPoolScrollY_,
                    kReadyPoolClipTop + 30.0f, kReadyPoolClipBottom - 30.0f);
                fc.toDeck = false;
                flyingCards_.push_back(fc);
            }
            if (deckFirstVisibleSlot_ >= 10) {
                bool restEmpty = true;
                for (int i = 11; i < static_cast<int>(selectedDeckIds_.size()); ++i) {
                    restEmpty = false;
                    break;
                }
                if (restEmpty) deckFirstVisibleSlot_ = 0;
            }
            if (audio_) audio_->PlaySfx("snd_card_lift", 0.75f);
            return;
        }
    }

    // Clicking a card in the Scrollable Backpack Pool adds/removes it.
    if (poolViewport.Contains(input.mouseX, input.mouseY)) {
        for (size_t i = 0; i < availableCardPool_.size(); ++i) {
            const int col = static_cast<int>(i) % kReadyPoolCols;
            const int row = static_cast<int>(i) / kReadyPoolCols;
            const float px = kReadyPoolStartX + static_cast<float>(col) * kReadyPoolStepX;
            const float py = kReadyPoolStartY + static_cast<float>(row) * kReadyPoolStepY - readyPoolScrollY_;
            if (py < kReadyPoolClipTop || py > kReadyPoolClipBottom) continue;
            if (!Rect{px - 40.0f, py - 46.0f, 80.0f, 92.0f}.Contains(input.mouseX, input.mouseY)) continue;
            const std::string& cid = availableCardPool_[i];
            inspectedCardId_ = cid;
            int star = 0, shape = 0, maxShape = 0;
            QuerySavedCardStarShape(cid, star, shape, maxShape);

            auto it = std::find(selectedDeckIds_.begin(), selectedDeckIds_.end(), cid);
            if (it != selectedDeckIds_.end()) {
                const int slotIdx = static_cast<int>(it - selectedDeckIds_.begin());
                selectedDeckIds_.erase(it);
                if (enableFlyingCards) {
                    const int vis = std::clamp(slotIdx - deckFirstVisibleSlot_, 0, kReadyVisibleDeckCols - 1);
                    FlyingCardAnim fc{};
                    fc.cardId = cid;
                    fc.star = star;
                    fc.shape = shape;
                    fc.startX = kReadyDeckStartX + static_cast<float>(vis) * kReadyDeckStepX;
                    fc.startY = kReadyDeckY;
                    fc.targetX = px;
                    fc.targetY = py;
                    fc.toDeck = false;
                    flyingCards_.push_back(fc);
                }
                if (deckFirstVisibleSlot_ >= 10) {
                    bool restEmpty = true;
                    for (int k = 11; k < static_cast<int>(selectedDeckIds_.size()); ++k) {
                        restEmpty = false;
                        break;
                    }
                    if (restEmpty) deckFirstVisibleSlot_ = 0;
                }
                if (audio_) audio_->PlaySfx("snd_card_lift", 0.7f);
            } else if (static_cast<int>(selectedDeckIds_.size()) < maxDeckSlots) {
                const int destSlot = static_cast<int>(selectedDeckIds_.size());
                selectedDeckIds_.push_back(cid);
                if (deckFirstVisibleSlot_ == 0 && destSlot >= 11) {
                    deckFirstVisibleSlot_ = 10;
                }
                if (destSlot >= deckFirstVisibleSlot_ + kReadyVisibleDeckCols) {
                    deckFirstVisibleSlot_ = destSlot - kReadyVisibleDeckCols + 1;
                }
                if (enableFlyingCards) {
                    const int vis = std::clamp(destSlot - deckFirstVisibleSlot_, 0, kReadyVisibleDeckCols - 1);
                    FlyingCardAnim fc{};
                    fc.cardId = cid;
                    fc.star = star;
                    fc.shape = shape;
                    fc.startX = px;
                    fc.startY = py;
                    fc.targetX = kReadyDeckStartX + static_cast<float>(vis) * kReadyDeckStepX;
                    fc.targetY = kReadyDeckY;
                    fc.toDeck = true;
                    fc.destSlot = destSlot;
                    flyingCards_.push_back(fc);
                }
                if (audio_) audio_->PlaySfx("snd_card_lift", 0.85f);
            } else {
                ShowToast("出战卡槽已满（最多 " + std::to_string(maxDeckSlots) + " 张），点击上方已选卡片可卸下", 100);
                if (audio_) audio_->PlaySfx("snd_button", 0.65f);
            }
            return;
        }
    }
}

bool FvmGameApp::TryExecutePlantOrShovel(int col, int row) {
    const WorldPos wp = battle_.GridToWorld(col, row);
    bool isWaterCell = false;
    if (const GridCell* cell = battle_.GetCell(col, row)) {
        isWaterCell = (cell->terrain == TerrainType::Water);
    }

    if (holdingShovel_) {
        bool hasPlayerCard = false;
        for (const auto& up : battle_.GetCards()) {
            const CardBase* c = up.get();
            if (c != nullptr && c->alive && c->cardId == "player" &&
                c->gridCol == col && c->gridRow == row) {
                hasPlayerCard = true;
                break;
            }
        }

        const CardBase* targetCard = nullptr;
        if (const GridCell* cell = battle_.GetCell(col, row)) {
            for (CardLayer layer : kShovelLayerOrder) {
                const EntityId cid = cell->cardLayers[static_cast<int>(layer)];
                if (cid == kInvalidEntityId) continue;
                const CardBase* c = battle_.FindCard(cid);
                if (c != nullptr && c->alive && c->canShovelRemove && c->cardId != "player") {
                    targetCard = c;
                    break;
                }
            }
        }
        if (!targetCard) {
            for (CardLayer layer : kShovelLayerOrder) {
                for (const auto& up : battle_.GetCards()) {
                    const CardBase* c = up.get();
                    if (c != nullptr && c->alive && c->canShovelRemove && c->cardId != "player" &&
                        c->layer == layer && c->gridCol == col && c->gridRow == row) {
                        targetCard = c;
                        break;
                    }
                }
                if (targetCard) break;
            }
        }

        const std::string shovelSpr = progression_.GetShovelSpriteName(saveData_);
        if (targetCard != nullptr) {
            const std::string targetCardId = targetCard->cardId;
            const int targetShape = targetCard->shape;
            const int targetStar = targetCard->star;
            const float targetX = targetCard->x;
            const float targetY = targetCard->y;
            if (battle_.ShovelCell(col, row)) {
                activeVfx_.push_back({shovelSpr, targetX + 10.0f, targetY - 55.0f, 1.8f, 0, 16});
                activeVfx_.push_back({isWaterCell ? "spr_enter_water_effect" : "spr_place_effect",
                                      wp.x, wp.y + (isWaterCell ? 20.0f : 12.0f), 1.8f, 0, 16});
                if (audio_) audio_->PlaySfx(isWaterCell ? "snd_enter_water" : "snd_place2", 0.85f);
                const CardDef* def = battle_.FindCardDef(targetCardId);
                if (!def) def = catalog_.FindCard(targetCardId);
                if (def) {
                    const int starIdx = std::clamp(targetStar, 0, kMaxCardStars - 1);
                    const int shapeIdx = std::clamp(targetShape, 0, ProgressionSystem::kMaxCardShapeIndex);
                    const int baseCost = def->GetShape(shapeIdx).cost[static_cast<size_t>(starIdx)];
                    const float ratio = progression_.GetShovelFlameRecoveryRatio(saveData_);
                    const int refund = static_cast<int>(
                        std::lround(static_cast<double>(baseCost) * static_cast<double>(ratio)));
                    if (refund > 0) {
                        battle_.AddFlame(refund);
                        char buf[32];
                        std::snprintf(buf, sizeof(buf), "+%d", refund);
                        floatingLabels_.push_back({buf, wp.x, wp.y - 44.0f, 0xFFFFEA75u, 0, 36});
                        flamePopTicks_ = 14;
                    }
                }
            }
        } else {
            // Upstream obj_shovel_slot/Step_0.gml:136-149: empty cell (or non-removable card) still plays
            // spr_shovel + dirt/water splash + snd_place2/snd_enter_water and puts down the shovel.
            if (hasPlayerCard) {
                ShowToast("主角出战后不可撤回或铲除！", 110);
            }
            activeVfx_.push_back({shovelSpr, wp.x + 10.0f, wp.y - 55.0f, 1.8f, 0, 16});
            activeVfx_.push_back({isWaterCell ? "spr_enter_water_effect" : "spr_place_effect",
                                  wp.x, wp.y + (isWaterCell ? 20.0f : 12.0f), 1.8f, 0, 16});
            if (audio_) audio_->PlaySfx(isWaterCell ? "snd_enter_water" : "snd_place2", 0.85f);
        }
        holdingShovel_ = false;
        draggingAction_ = false;
        return true;
    }

    const auto& slots = battle_.GetSlots();
    if (heldSlotIdx_ >= 0 && heldSlotIdx_ < static_cast<int>(slots.size())) {
        const auto& heldSlot = slots[static_cast<size_t>(heldSlotIdx_)];
        // Upstream replace_placement option: if enabled and blocked only by a replaceable same-layer plant,
        // remove ONLY that target CardLayer via SpriteAnimSystem::ReplaceCardAtLayer (never touches other layers!).
        if (progression_.GetConfigFlag(saveData_, "cfg_replace_place", false) &&
            !battle_.CanPlaceCard(heldSlot.cardId, col, row, heldSlot.shape)) {
            std::string effCardId = heldSlot.cardId;
            int effShape = heldSlot.shape;
            if (effCardId == "magic_chicken") {
                const std::string prevId = SpriteAnimSystem::GetBattlePrevPlacedCardId(battle_);
                if (!prevId.empty()) {
                    effCardId = prevId;
                    int pStar = 0, pShape = 0, pMaxSh = 0;
                    QuerySavedCardStarShape(prevId, pStar, pShape, pMaxSh);
                    effShape = pShape;
                }
            }
            const CardDef* newDef = battle_.FindCardDef(effCardId);
            if (!newDef) newDef = catalog_.FindCard(effCardId);
            const GridCell* cell = battle_.GetCell(col, row);
            if (newDef && cell && newDef->layer != CardLayer::Floating) {
                const CardShapeStats& newSt = newDef->GetShape(effShape);
                if (newSt.featureType != "upgrade") {
                    const EntityId occId = cell->cardLayers[static_cast<int>(newDef->layer)];
                    const CardBase* occ = (occId != kInvalidEntityId) ? battle_.FindCard(occId) : nullptr;
                    bool protectedKing = false;
                    if (occ) {
                        if ((newSt.featureType == "bun" || newSt.featureType == "king_bun") &&
                            occ->shapeFeature == "king_bun") {
                            protectedKing = true;
                        }
                        if ((newSt.featureType == "tbun" || newSt.featureType == "king_tbun") &&
                            occ->shapeFeature == "king_tbun") {
                            protectedKing = true;
                        }
                    }
                    if (occ && occ->alive && occ->canShovelRemove && occ->cardId != "player" &&
                        !protectedKing) {
                        SpriteAnimSystem::ReplaceCardAtLayer(battle_, col, row, newDef->layer);
                    }
                }
            }
        }
        const EntityId placed = battle_.PlaceCardFromSlot(static_cast<size_t>(heldSlotIdx_), col, row);
        if (placed != kInvalidEntityId) {
            activeVfx_.push_back({isWaterCell ? "spr_enter_water_effect" : "spr_place_effect",
                                  wp.x, wp.y + (isWaterCell ? 18.0f : 12.0f), 1.8f, 0, 14});
            if (audio_) audio_->PlaySfx(isWaterCell ? "snd_enter_water" : "snd_place1", 0.85f);
            heldSlotIdx_ = -1;
            draggingAction_ = false;
            pointerStartedOnSlot_ = false;
            return true;
        }
    }
    return false;
}

std::string FvmGameApp::DescribeCardPlacementFailure(int col, int row) const {
    const GridCell* cell = battle_.GetCell(col, row);
    if (!cell) return "当前位置无法放置该卡片";
    if (cell->terrain == TerrainType::Blocked) {
        return "当前障碍格无法放置卡片";
    }

    const auto& slots = battle_.GetSlots();
    if (heldSlotIdx_ < 0 || heldSlotIdx_ >= static_cast<int>(slots.size())) {
        return "当前位置无法放置该卡片";
    }

    std::string cardId = slots[static_cast<size_t>(heldSlotIdx_)].cardId;
    int shape = slots[static_cast<size_t>(heldSlotIdx_)].shape;
    if (cardId == "magic_chicken") {
        const std::string prevId = SpriteAnimSystem::GetBattlePrevPlacedCardId(battle_);
        if (prevId.empty()) {
            return "请先放置一张其他卡片后再使用幻幻鸡";
        }
        cardId = prevId;
        int pStar = 0, pMaxSh = 0;
        QuerySavedCardStarShape(prevId, pStar, shape, pMaxSh);
    }

    const CardDef* def = battle_.FindCardDef(cardId);
    if (!def) def = catalog_.FindCard(cardId);
    if (!def) return "当前位置无法放置该卡片";

    const CardShapeStats& st = def->GetShape(shape);
    const bool isWaterCell = (cell->terrain == TerrainType::Water);

    // 1. Upgrade / targeted card missing its required base card on this cell
    if (st.targetCard != "none") {
        bool hasTargetBase = false;
        for (int l = 0; l < 4; ++l) {
            const EntityId cid = cell->cardLayers[l];
            if (cid == kInvalidEntityId) continue;
            for (const auto& up : battle_.GetCards()) {
                const CardBase* c = up.get();
                if (c != nullptr && c->id == cid && c->alive && c->hp > 0.0f &&
                    c->cardId == st.targetCard) {
                    hasTargetBase = true;
                    break;
                }
            }
            if (hasTargetBase) break;
        }
        if (!hasTargetBase) {
            if (const CardDef* targetDef = catalog_.FindCard(st.targetCard)) {
                const std::string& targetName = targetDef->GetShape(0).name;
                if (!targetName.empty()) {
                    return "需放置在对应的基础卡片【" + targetName + "】上";
                }
            }
            return "需放置在对应的基础卡片上";
        }
    }

    // 2. Water carrier / lilypad (wooden_plate, cotton_candy)
    if (def->layer == CardLayer::Base) {
        if (!isWaterCell) {
            return "水路承载盘只能放置在水路";
        }
        if (cell->cardLayers[static_cast<int>(CardLayer::Base)] != kInvalidEntityId) {
            return progression_.GetConfigFlag(saveData_, "cfg_replace_place", false)
                ? "当前位置承载卡片不可被替换"
                : "当前位置已有卡片（可在设置开启替换放置）";
        }
    }

    // 3. Water-only vs Land / Water without carrier
    const bool isWaterOnly = (st.featureType == "water" ||
                              (st.featureType == "normal" && def->featureType == "water"));
    const bool isAmphi = (st.featureType == "amphi");
    const bool isDwarf = (st.featureType == "dwarf");

    if (def->layer == CardLayer::Main && isWaterOnly && !isWaterCell) {
        return "水生卡片只能放置在水路";
    }
    if (isWaterCell) {
        if (def->layer == CardLayer::Main && isDwarf) {
            return "该卡片无法放置在水路";
        }
        const bool needsCarrier =
            (def->layer == CardLayer::Overlay) ||
            (def->layer == CardLayer::Main && !isWaterOnly && !isAmphi);
        if (needsCarrier && cell->cardLayers[static_cast<int>(CardLayer::Base)] == kInvalidEntityId) {
            return "水路请先放置木盘子或棉花糖";
        }
    }

    // 4. Same-layer occupancy on land or valid carrier
    const int layerIdx = static_cast<int>(def->layer);
    if (layerIdx >= 0 && layerIdx < 4 && cell->cardLayers[layerIdx] != kInvalidEntityId) {
        if (!progression_.GetConfigFlag(saveData_, "cfg_replace_place", false)) {
            return "当前位置已有卡片（可在设置开启替换放置）";
        }
        return "当前位置卡片不可被直接替换";
    }

    return "当前位置无法放置该卡片";
}

float FvmGameApp::BattleSlotX(int slotIndex) const {
    if (slotIndex < 14) {
        return kBattleSlotStartX + static_cast<float>(slotIndex) * kBattleSlotStepX;
    }
    return kBattleSlotStartX + 14.0f * kBattleSlotStepX;
}

float FvmGameApp::BattleSlotY(int slotIndex) const {
    if (slotIndex < 14) return kBattleSlotY;
    return kBattleSlotY + static_cast<float>(slotIndex - 13) * 118.0f;
}

void FvmGameApp::GetBattleShovelAnchor(int slotCount, float& outX, float& outY) const {
    const float base = kBattleFlameBoxX + 83.0f * 1.8f + 80.0f;
    if (slotCount <= 14) {
        outX = base + 90.0f * static_cast<float>(std::max(1, slotCount) - 1);
        outY = 0.0f;
    } else {
        outX = base + 90.0f * 13.0f - 33.0f;
        outY = 118.0f * static_cast<float>(slotCount - 14) + 17.0f;
    }
}

void FvmGameApp::UpdateFlameAutoCollect(const InputState& input) {
    if (battle_.GetOutcome() != BattleOutcome::InProgress) return;
    if (battle_.IsPaused() || pauseMenuOpen_ || awaitingInitialPlayerPlacement_) return;

    // Pointer hover/click/drag still collects immediately.
    HarvestFlamesWithVfx(false, input.mouseX, input.mouseY, 56.0f);

    std::vector<EntityId> mature;
    std::unordered_set<EntityId> alive;
    for (const auto& fl : battle_.GetFlames()) {
        if (fl.collected) continue;
        alive.insert(fl.id);
        // Upstream obj_flame/Step_0.gml: auto-collect timer starts ONLY after landing!
        if (!SpriteAnimSystem::IsFlameLanded(fl.id)) {
            continue;
        }
        auto it = flameAgeFrames_.find(fl.id);
        if (it == flameAgeFrames_.end()) {
            flameAgeFrames_.emplace(fl.id, 1);
        } else {
            ++it->second;
            if (autoCollectFlame_ && it->second >= 60) {
                mature.push_back(fl.id);
            }
        }
    }
    for (auto it = flameAgeFrames_.begin(); it != flameAgeFrames_.end();) {
        if (alive.count(it->first) == 0) it = flameAgeFrames_.erase(it);
        else ++it;
    }
    for (EntityId id : mature) {
        for (const auto& fl : battle_.GetFlames()) {
            if (fl.id == id && !fl.collected) {
                HarvestFlamesWithVfx(false, fl.x, fl.y, 4.0f);
                break;
            }
        }
        flameAgeFrames_.erase(id);
    }
}

void FvmGameApp::ExitBattleToOrigin() {
    battleBgmSilencedForPause_ = false;
    SyncSettingsFromSave();
    if (isCustomLabBattle_) {
        EnterMenu();
        townPanels_.Open(TownPanelKind::Laboratory);
    } else if (returnToTowerCake_) {
        EnterTowerCake();
    } else {
        EnterMap();
    }
}

void FvmGameApp::ReturnToReadyRoomFromDefeat() {
    if (isCustomLabBattle_ || !levelLoaded_) {
        ExitBattleToOrigin();
        return;
    }
    battleBgmSilencedForPause_ = false;
    SyncSettingsFromSave();
    RebuildAvailableCardPool();

    const int maxDeckSlots = std::clamp(progression_.GetMaxDeckSlots(saveData_), 1,
                                        ProgressionSystem::kAbsoluteMaxDeckSlots);
    std::vector<std::string> preservedDeck;
    preservedDeck.reserve(selectedDeckIds_.size());
    for (const auto& cid : selectedDeckIds_) {
        if (static_cast<int>(preservedDeck.size()) >= maxDeckSlots) break;
        if (std::find(availableCardPool_.begin(), availableCardPool_.end(), cid) != availableCardPool_.end() &&
            std::find(preservedDeck.begin(), preservedDeck.end(), cid) == preservedDeck.end()) {
            preservedDeck.push_back(cid);
        }
    }
    if (!preservedDeck.empty()) {
        selectedDeckIds_ = std::move(preservedDeck);
    } else {
        BuildDefaultDeckForLevel(activeLevelCfg_, 1);
    }

    flyingCards_.clear();
    pauseMenuOpen_ = false;
    pauseConfirmMode_ = 0;
    awaitingInitialPlayerPlacement_ = false;
    enemyPreviewModalOpen_ = false;
    readyPreviewPage_ = 0;
    readyQuitConfirmOpen_ = false;
    readyGuideConfirmOpen_ = false;
    towerConfirmOpen_ = false;
    CloseWorldMapModal();
    campPortModalOpen_ = false;
    campPortClosing_ = false;
    townPanels_.Close();
    battleStartAnimTicks_ = 0;
    deckFirstVisibleSlot_ = 0;
    readyPoolScrollY_ = 0.0f;
    prevReadyPoolScrollY_ = 0.0f;
    readyPoolScrollTargetY_ = 0.0f;
    readyPoolTouchDragging_ = false;
    readyScrollbarDragging_ = false;
    if (!selectedDeckIds_.empty()) {
        inspectedCardId_ = selectedDeckIds_.front();
    }
    if (!inRoomTransCallback_) {
        roomTransMode_ = 0;
        roomTransElapsed_ = 0.0f;
        roomTransAction_ = nullptr;
    }
    room_ = RoomId::Ready;
    roomFadeTicks_ = (!inRoomTransCallback_ && GetUiAnimLevel() >= 1) ? 14 : 0;
    PrefetchActiveLevelAssets();
    RefreshTaskTipMode();
    if (audio_) audio_->PlayBgm("mus_readyroom", 0.55f, true);
    if (initialized_) PersistSave();
}

void FvmGameApp::HarvestFlamesWithVfx(bool collectAll, float nearX, float nearY, float radius) {
    struct PreFlame { uint32_t id; float x; float y; int val; };
    std::vector<PreFlame> before;
    for (const auto& f : battle_.GetFlames()) {
        if (!f.collected) {
            before.push_back({f.id, f.x, f.y, f.value});
        }
    }
    if (before.empty()) return;

    const int gained = collectAll
        ? battle_.CollectAllFlames()
        : battle_.CollectFlamesNear(nearX, nearY, radius);
    if (gained <= 0) return;

    for (const auto& pf : before) {
        bool stillUncollected = false;
        for (const auto& f : battle_.GetFlames()) {
            if (f.id == pf.id && !f.collected) {
                stillUncollected = true;
                break;
            }
        }
        if (!stillUncollected) {
            flyingFlames_.push_back({pf.x, pf.y, pf.val, 0, 30});
            char buf[24];
            std::snprintf(buf, sizeof(buf), "+%d", pf.val);
            floatingLabels_.push_back({buf, pf.x, pf.y - 18.0f, 0xFFFFEA75u, 0, 30});
        }
    }
    flamePopTicks_ = 14;
    if (audio_) {
        audio_->PlaySfx("snd_flame_collect", 0.78f, 45);
    }
}

void FvmGameApp::TickBattle(const InputState& input) {
    SnapshotBattleInterpolation();
    if (flameWarningTicks_ > 0) --flameWarningTicks_;
    if (flamePopTicks_ > 0) --flamePopTicks_;
    if (!progression_.GetConfigFlag(saveData_, "cfg_screen_shake", true)) {
        battleShakeTicks_ = 0;
    } else if (!battle_.IsPaused() && battleShakeTicks_ > 0) {
        --battleShakeTicks_;
    }
    if (!progression_.GetConfigFlag(saveData_, "cfg_screen_flash", true)) {
        screenFlashTicks_ = 0;
    } else if (!battle_.IsPaused() && screenFlashTicks_ > 0) {
        --screenFlashTicks_;
    }

    for (auto& ff : flyingFlames_) ++ff.age;
    flyingFlames_.erase(
        std::remove_if(flyingFlames_.begin(), flyingFlames_.end(),
                       [](const FlyingFlameOrb& f) { return f.age >= f.duration; }),
        flyingFlames_.end());

    for (auto& fl : floatingLabels_) {
        ++fl.age;
        fl.y -= 0.85f;
    }
    floatingLabels_.erase(
        std::remove_if(floatingLabels_.begin(), floatingLabels_.end(),
                       [](const FloatingLabel& l) { return l.age >= l.duration; }),
        floatingLabels_.end());

    // 1. Two-stage victory/defeat settlement interaction.
    if (battle_.GetOutcome() != BattleOutcome::InProgress) {
        HandleBattleSettlementIfNeeded();
        ++settlementTimer_;
        const bool win = (battle_.GetOutcome() == BattleOutcome::Victory);
        const bool advance = input.leftPressed || input.lastKeyCode == kKeySpace;
        if (!win && input.lastKeyCode == kKeyR) {
            if (audio_) audio_->PlaySfx("snd_button", 0.85f);
            StartBattle(true);
            return;
        }
        if (advance) {
            if (win && settlementStage_ == 0) {
                settlementStage_ = 1;
                if (audio_) audio_->PlaySfx("snd_button", 0.85f);
            } else {
                if (audio_) audio_->PlaySfx("snd_button", 0.85f);
                // Upstream obj_battle_pause_manager/Step_2.gml:17-38:
                // Defeat on non-laboratory levels returns to Ready Room; Victory returns to Map / Tower Cake.
                if (!win && !isCustomLabBattle_) {
                    StartRoomTransition([this]() { ReturnToReadyRoomFromDefeat(); });
                } else {
                    StartRoomTransition([this]() { ExitBattleToOrigin(); });
                }
            }
            return;
        }
        return;
    }

    // 2. Pause menu + original secondary confirmation dialog.
    if (pauseMenuOpen_) {
        if (pauseConfirmMode_ != 0) {
            if (input.rightPressed || input.lastKeyCode == kKeyEsc) {
                pauseConfirmMode_ = 0;
                if (audio_) audio_->PlaySfx("snd_button", 0.75f);
                return;
            }
            if (!input.leftPressed) return;
            const Rect okR{960.0f - 80.0f - 55.0f, 540.0f + 70.0f - 20.0f, 110.0f, 40.0f};
            const Rect cancelR{960.0f + 80.0f - 55.0f, 540.0f + 70.0f - 20.0f, 110.0f, 40.0f};
            if (okR.Contains(input.mouseX, input.mouseY)) {
                const int mode = pauseConfirmMode_;
                pauseConfirmMode_ = 0;
                quitConfirmClickLockTicks_ = 12;
                if (audio_) audio_->PlaySfx("snd_button", 0.85f);
                if (mode == 1) {
                    pauseMenuOpen_ = false;
                    awaitingInitialPlayerPlacement_ = false;
                    StartRoomTransition([this]() { ExitBattleToOrigin(); });
                } else {
                    pauseMenuOpen_ = false;
                    StartRoomTransition([this]() { StartBattle(true); });
                }
            } else if (cancelR.Contains(input.mouseX, input.mouseY)) {
                pauseConfirmMode_ = 0;
                quitConfirmClickLockTicks_ = 12;
                if (audio_) audio_->PlaySfx("snd_button", 0.75f);
            }
            return;
        }
        if (input.lastKeyCode == kKeyEsc) {
            pauseMenuOpen_ = false;
            SetPaused(false);
            return;
        }
        const Rect quitBtn     = SpriteBounds("spr_common_button", 960.0f - 75.0f, 540.0f + 70.0f, 0.75f, 0.75f);
        const Rect restartBtn  = SpriteBounds("spr_common_button", 960.0f + 75.0f, 540.0f + 70.0f, 0.75f, 0.75f);
        const Rect settingsBtn = SpriteBounds("spr_common_button", 960.0f - 75.0f, 540.0f + 120.0f, 0.75f, 0.75f);
        const Rect resumeBtn   = SpriteBounds("spr_common_button", 960.0f + 75.0f, 540.0f + 120.0f, 0.75f, 0.75f);
        if (input.leftPressed) {
            if (resumeBtn.Contains(input.mouseX, input.mouseY)) {
                pauseMenuOpen_ = false;
                SetPaused(false);
                if (audio_) audio_->PlaySfx("snd_button", 0.8f);
                return;
            }
            if (settingsBtn.Contains(input.mouseX, input.mouseY)) {
                if (audio_) audio_->PlaySfx("snd_button", 0.80f);
                if (initialized_) PersistSave();
                townPanels_.Open(TownPanelKind::ConfigMenu);
                return;
            }
            if (restartBtn.Contains(input.mouseX, input.mouseY)) {
                pauseConfirmMode_ = 2;
                if (audio_) audio_->PlaySfx("snd_button", 0.80f);
                return;
            }
            if (quitBtn.Contains(input.mouseX, input.mouseY)) {
                pauseConfirmMode_ = 1;
                if (audio_) audio_->PlaySfx("snd_button", 0.80f);
                return;
            }
        }
        return;
    }

    const Rect speedTextR{16.0f, 16.0f, 296.0f, 38.0f};
    const Rect menuBtnR = SpriteBounds("spr_common_button", 1810.0f, 44.0f, 0.55f, 0.55f);

    // 3. Opening auto-pause placement of the protagonist.
    if (awaitingInitialPlayerPlacement_) {
        if (input.lastKeyCode == kKeyEsc) {
            pauseMenuOpen_ = true;
            SetPaused(true);
            return;
        }
        if (input.leftPressed) {
            const GridCoord gc = battle_.WorldToGrid(input.mouseX, input.mouseY + 35.0f);
            if (gc.valid) {
                bool deployed = false;
                if (playerSys_.CanDeployAt(battle_, gc.col, gc.row)) {
                    deployed = playerSys_.DeployAt(battle_, gc.col, gc.row);
                }
                if (deployed) {
                    awaitingInitialPlayerPlacement_ = false;
                    playerSys_.SetDeployArmed(false);
                    if (!pauseMenuOpen_) battle_.SetPaused(false);
                    wasPlayerDeployed_ = true;
                    if (audio_) audio_->PlaySfx("snd_place1", 0.85f);
                    ShowToast("★ 主角已上阵！", 70);
                } else {
                    if (audio_) audio_->PlaySfx("snd_button", 0.70f);
                    ShowToast("该格已被占用或不可部署，请点击空地", 85);
                }
                return;
            }
            if (menuBtnR.Contains(input.mouseX, input.mouseY)) {
                pauseMenuOpen_ = true;
                SetPaused(true);
                if (audio_) audio_->PlaySfx("snd_button", 0.80f);
                return;
            }
            if (speedTextR.Contains(input.mouseX, input.mouseY)) {
                speedMultiplier_ = (speedMultiplier_ >= 2) ? 1 : 2;
                if (audio_) audio_->PlaySfx("snd_button", 0.75f);
                return;
            }
            return;
        }
        if (input.lastKeyCode == kKeySpace) {
            SetPaused(true);
        }
        return;
    }

    // 4. Keyboard shortcuts (PC / 2in1 — upstream default Shovel=Tab, Slots 1..21=1..0/Q..Y/A..G + custom keybinds)
    const auto& slots = battle_.GetSlots();
    const int pressedSlotHotkey = MatchPressedSlotHotkey(input.lastKeyCode, static_cast<int>(slots.size()));
    if (input.lastKeyCode == kKeyEsc) {
        pauseMenuOpen_ = true;
        SetPaused(true);
        return;
    } else if (input.lastKeyCode == kKeySpace) {
        SetPaused(!battle_.IsPaused());
        if (audio_) audio_->PlaySfx("snd_button", 0.75f);
        return;
    } else if (input.lastKeyCode == kKeyShiftLeft || input.lastKeyCode == kKeyShiftRight) {
        speedMultiplier_ = (speedMultiplier_ >= 2) ? 1 : 2;
        if (audio_) audio_->PlaySfx("snd_button", 0.75f);
        return;
    } else if (MatchesHotkeyCode(input.lastKeyCode, GetShovelHotkeyCode())) {
        holdingShovel_ = !holdingShovel_;
        heldSlotIdx_ = -1;
        draggingAction_ = false;
        pointerStartedOnSlot_ = false;
        if (holdingShovel_ && audio_) {
            audio_->PlaySfx("snd_shovel", 0.8f);
        }
        if (holdingShovel_ && progression_.GetConfigFlag(saveData_, "cfg_quick_place", false)) {
            const GridCoord gc = battle_.WorldToGrid(input.mouseX, input.mouseY + 35.0f);
            if (gc.valid) {
                TryExecutePlantOrShovel(gc.col, gc.row);
            }
            holdingShovel_ = false;
        }
    } else if (pressedSlotHotkey >= 0 && pressedSlotHotkey < static_cast<int>(slots.size())) {
        const int idx = pressedSlotHotkey;
        const auto& sl = slots[static_cast<size_t>(idx)];
        const bool magicChickenBlocked =
            (sl.cardId == "magic_chicken" && SpriteAnimSystem::GetBattlePrevPlacedCardId(battle_).empty());
        const int cost = battle_.GetEffectiveSlotCost(static_cast<size_t>(idx));
        if (heldSlotIdx_ == idx) {
            heldSlotIdx_ = -1;
            draggingAction_ = false;
            pointerStartedOnSlot_ = false;
        } else if (magicChickenBlocked) {
            ShowToast("请先放置一张其他卡片后再使用幻幻鸡", 85);
            if (audio_) audio_->PlaySfx("snd_button", 0.6f);
        } else if (sl.cooldownRemaining <= 0 && battle_.GetFlame() >= cost) {
            heldSlotIdx_ = idx;
            holdingShovel_ = false;
            draggingAction_ = false;
            pointerStartedOnSlot_ = false;
            if (progression_.GetConfigFlag(saveData_, "cfg_quick_place", false)) {
                const GridCoord gc = battle_.WorldToGrid(input.mouseX, input.mouseY + 35.0f);
                if (gc.valid) {
                    TryExecutePlantOrShovel(gc.col, gc.row);
                }
                heldSlotIdx_ = -1;
            }
        } else if (battle_.GetFlame() < cost) {
            flameWarningTicks_ = 28;
        }
    }

    if (input.rightPressed) {
        heldSlotIdx_ = -1;
        holdingShovel_ = false;
        draggingAction_ = false;
        pointerStartedOnSlot_ = false;
    }

    float shovelX = 0.0f, shovelY = 0.0f;
    GetBattleShovelAnchor(static_cast<int>(slots.size()), shovelX, shovelY);
    const Rect shovelR{shovelX, shovelY, 150.0f, 150.0f};

    // 5. Dual-mode Pointer Down / Drag / Release interaction
    bool playerPointerConsumed = false;
    if (input.leftPressed && playerSys_.IsDeployed() && playerSys_.GetActiveGemCount() > 0) {
        for (size_t gi = 0; gi < playerSys_.GetActiveGemCount(); ++gi) {
            const float gx = 390.0f;
            const float gy = 213.0f + static_cast<float>(gi) * 80.0f;
            if (Rect{gx - 40.0f, gy - 40.0f, 80.0f, 80.0f}.Contains(input.mouseX, input.mouseY)) {
                playerPointerConsumed = true;
                break;
            }
        }
    }
    if (input.leftPressed) {
        pointerDownX_ = input.mouseX;
        pointerDownY_ = input.mouseY;
        pointerStartedOnSlot_ = false;
        draggingAction_ = false;

        if (!playerPointerConsumed) {
            if (speedTextR.Contains(input.mouseX, input.mouseY)) {
                speedMultiplier_ = (speedMultiplier_ >= 2) ? 1 : 2;
                if (audio_) audio_->PlaySfx("snd_button", 0.75f);
                return;
            }
            if (menuBtnR.Contains(input.mouseX, input.mouseY)) {
                pauseMenuOpen_ = true;
                SetPaused(true);
                if (audio_) audio_->PlaySfx("snd_button", 0.8f);
                return;
            }
            if (shovelR.Contains(input.mouseX, input.mouseY)) {
                if (holdingShovel_) {
                    holdingShovel_ = false;
                } else {
                    holdingShovel_ = true;
                    heldSlotIdx_ = -1;
                    pointerStartedOnSlot_ = true;
                }
                if (audio_) audio_->PlaySfx("snd_shovel", 0.8f);
                return;
            }

            for (size_t i = 0; i < slots.size(); ++i) {
                const float cx = BattleSlotX(static_cast<int>(i));
                const float cy = BattleSlotY(static_cast<int>(i));
                const Rect slotR{cx - 45.0f, cy - 65.0f, 90.0f, 124.0f};
                if (!slotR.Contains(input.mouseX, input.mouseY)) continue;
                const int cost = battle_.GetEffectiveSlotCost(i);
                const bool magicChickenBlocked =
                    (slots[i].cardId == "magic_chicken" &&
                     SpriteAnimSystem::GetBattlePrevPlacedCardId(battle_).empty());
                // v3.2.0: clicking the already-selected card slot immediately deselects it.
                if (heldSlotIdx_ == static_cast<int>(i)) {
                    heldSlotIdx_ = -1;
                    pointerStartedOnSlot_ = false;
                    draggingAction_ = false;
                    if (audio_) audio_->PlaySfx("snd_button", 0.72f);
                } else if (magicChickenBlocked) {
                    ShowToast("请先放置一张其他卡片后再使用幻幻鸡", 85);
                    if (audio_) audio_->PlaySfx("snd_button", 0.6f);
                } else if (slots[i].cooldownRemaining > 0) {
                    ShowToast("卡片冷却中，请稍候！", 70);
                    if (audio_) audio_->PlaySfx("snd_button", 0.6f);
                } else if (battle_.GetFlame() < cost) {
                    flameWarningTicks_ = 30;
                    ShowToast("火苗不足！", 70);
                    if (audio_) audio_->PlaySfx("snd_button", 0.6f);
                } else {
                    heldSlotIdx_ = static_cast<int>(i);
                    holdingShovel_ = false;
                    pointerStartedOnSlot_ = true;
                    if (audio_) audio_->PlaySfx("snd_card_lift", 0.8f);
                }
                return;
            }

            const GridCoord gc = battle_.WorldToGrid(input.mouseX, input.mouseY + 35.0f);
            if (gc.valid) {
                if (holdingShovel_ || heldSlotIdx_ >= 0) {
                    if (!TryExecutePlantOrShovel(gc.col, gc.row) && heldSlotIdx_ >= 0) {
                        ShowToast(DescribeCardPlacementFailure(gc.col, gc.row), 95);
                    }
                    return;
                }
            } else {
                heldSlotIdx_ = -1;
                holdingShovel_ = false;
                draggingAction_ = false;
            }
        }
    }

    if (input.leftHeld && pointerStartedOnSlot_ && (heldSlotIdx_ >= 0 || holdingShovel_)) {
        const float dx = input.mouseX - pointerDownX_;
        const float dy = input.mouseY - pointerDownY_;
        if ((dx * dx + dy * dy) > (20.0f * 20.0f)) {
            draggingAction_ = true;
        }
    }

    if (input.leftReleased && draggingAction_) {
        const GridCoord gc = battle_.WorldToGrid(input.mouseX, input.mouseY + 35.0f);
        if (gc.valid) {
            if (!TryExecutePlantOrShovel(gc.col, gc.row) && heldSlotIdx_ >= 0) {
                ShowToast(DescribeCardPlacementFailure(gc.col, gc.row), 95);
                heldSlotIdx_ = -1;
            }
        } else {
            heldSlotIdx_ = -1;
            holdingShovel_ = false;
        }
        draggingAction_ = false;
        pointerStartedOnSlot_ = false;
    } else if (!input.leftHeld) {
        pointerStartedOnSlot_ = false;
        draggingAction_ = false;
    }

    // 6. Step deterministic 60Hz battle simulation + MapHazardSystem (1x / 2x speed)
    if (!battle_.IsPaused()) {
        // Sync equipped card attire sprites onto live cards so SpriteAnimSystem uses attire frame counts.
        for (const auto& up : battle_.GetCards()) {
            CardBase* c = up.get();
            if (!c || !c->alive || c->cardId == "melon_shield" || c->cardId == "soda_bubble") {
                continue;
            }
            if (const OwnedCardSave* oc = progression_.FindOwnedCard(saveData_, c->cardId)) {
                if (oc->attireId > 0) {
                    const std::string attireSpr =
                        progression_.GetCardEquippedAttireSprite(saveData_, c->cardId, c->shape);
                    if (!attireSpr.empty() && (!sprites_ || sprites_->FindSprite(attireSpr) != nullptr)) {
                        c->spriteName = attireSpr;
                    }
                }
            }
        }
        const InputState emptyInput{};
        for (int s = 0; s < speedMultiplier_; ++s) {
            battle_.Step();
            mapHazards_.Step(battle_);
            playerSys_.Step(battle_, s == 0 ? input : emptyInput);

            if (battleGuideTipDelayTicks_ > 0) {
                --battleGuideTipDelayTicks_;
                if (battleGuideTipDelayTicks_ <= 0 && !pendingBattleGuideTip_.empty()) {
                    ShowToast(pendingBattleGuideTip_, 600);
                    pendingBattleGuideTip_.clear();
                }
            }
            const int curWaveNow = battle_.GetCurrentWave();
            if (curWaveNow != lastProgressWave_) {
                lastProgressWave_ = curWaveNow;
                waveProgressTicks_ = 0;
            } else if (curWaveNow > 0) {
                ++waveProgressTicks_;
            }

            WaveBannerEvent bannerEv{};
            if (SpriteAnimSystem::DrainWaveBannerEvent(battle_, bannerEv) && bannerEv.triggered) {
                hugeWaveBannerActive_ = true;
                hugeWaveBannerElite_ = bannerEv.isEliteWave;
                hugeWaveBannerTimer_ = 0;
                hugeWaveBannerScale_ = 0.2f;
                hugeWaveBannerAlpha_ = 0.0f;
            }
            if (hugeWaveBannerActive_) {
                if (hugeWaveBannerTimer_ < 20) {
                    hugeWaveBannerScale_ += 0.05f;
                    hugeWaveBannerAlpha_ = std::min(1.0f, hugeWaveBannerAlpha_ + 0.05f);
                } else if (hugeWaveBannerTimer_ < 30) {
                    hugeWaveBannerScale_ -= 0.02f;
                } else if (hugeWaveBannerTimer_ > 90) {
                    hugeWaveBannerAlpha_ -= 0.10f;
                }
                ++hugeWaveBannerTimer_;
                if (hugeWaveBannerTimer_ > 90 && hugeWaveBannerAlpha_ <= 0.001f) {
                    hugeWaveBannerActive_ = false;
                }
            }

            SpriteAnimSystem::DrainNewArmorDrops(armorDrops_);
            if (armorDrops_.size() > 64) {
                armorDrops_.erase(armorDrops_.begin(),
                                  armorDrops_.begin() + static_cast<long>(armorDrops_.size() - 64));
            }
            for (auto& ad : armorDrops_) {
                if (!ad.landed) {
                    ad.angleDeg += ad.angularVelDeg;
                    ad.x += ad.vx;
                    ad.y += ad.vy;
                    ad.vy += ad.gravity;
                    if (ad.inWater && ad.y >= ad.groundY - 25.0f) {
                        ad.alpha -= ad.isShield ? 0.08f : 0.04f;
                    } else if (!ad.inWater && ad.y >= ad.groundY) {
                        ad.y = ad.groundY;
                        ad.landed = true;
                    }
                } else {
                    ad.alpha -= 0.10f;
                }
            }
            armorDrops_.erase(
                std::remove_if(armorDrops_.begin(), armorDrops_.end(),
                               [](const ArmorDropVisual& ad) { return ad.alpha <= 0.01f; }),
                armorDrops_.end());

            if (battle_.GetOutcome() != BattleOutcome::InProgress) break;
        }
        SpriteAnimSystem::DrainNewDyingEnemies(dyingEnemies_);
        if (dyingEnemies_.size() > 48) {
            dyingEnemies_.erase(dyingEnemies_.begin(),
                                dyingEnemies_.begin() + static_cast<long>(dyingEnemies_.size() - 48));
        }
        for (auto& d : dyingEnemies_) {
            d.ageTicks += speedMultiplier_;
            const int deathDuration = std::max(1, d.frameCount * std::max(1, d.flashSpeed));
            if (d.ageTicks >= deathDuration) {
                const float fadeTicks = static_cast<float>(d.ageTicks - deathDuration);
                d.alpha = std::max(0.0f, 1.0f - fadeTicks / 14.0f);
            }
        }
        dyingEnemies_.erase(
            std::remove_if(dyingEnemies_.begin(), dyingEnemies_.end(),
                           [](const DyingEnemyVisual& d) { return d.alpha <= 0.01f; }),
            dyingEnemies_.end());
    }
    if (!wasPlayerDeployed_ && playerSys_.IsDeployed()) {
        ShowToast("★ 主角已上阵！", 70);
    }
    wasPlayerDeployed_ = playerSys_.IsDeployed();

    if (prevSlotCooldowns_.size() == slots.size() && slotReadyFlashTicks_.size() == slots.size()) {
        for (size_t i = 0; i < slots.size(); ++i) {
            if (slotReadyFlashTicks_[i] > 0) --slotReadyFlashTicks_[i];
            if (prevSlotCooldowns_[i] > 0 && slots[i].cooldownRemaining <= 0) {
                slotReadyFlashTicks_[i] = 18;
            }
            prevSlotCooldowns_[i] = slots[i].cooldownRemaining;
        }
    }

    // 7. Drain battle SFX & VFX events (+ trigger camera shake & screen flash when enabled)
    std::vector<SfxEvent> sfxBatch;
    std::vector<VfxEvent> vfxBatch;
    BattleEventBus::Instance().Drain(sfxBatch, vfxBatch);
    const bool allowShake = progression_.GetConfigFlag(saveData_, "cfg_screen_shake", true);
    const bool allowFlash = progression_.GetConfigFlag(saveData_, "cfg_screen_flash", true);
    for (const auto& s : sfxBatch) {
        if (audio_) {
            audio_->PlaySfx(s.soundName, s.volume, 40);
        }
        if (allowShake &&
            (s.soundName == "snd_coke_bomb_explode" || s.soundName == "snd_bottle_explode" ||
             s.soundName == "snd_kettle_bomb_explode" || s.soundName == "snd_mouse_clip_explode")) {
            battleShakeTicks_ = std::max(battleShakeTicks_, 12);
        }
    }
    for (const auto& v : vfxBatch) {
        activeVfx_.push_back({v.spriteName, v.x, v.y, v.scale, 0, v.durationFrames});
        if (allowShake &&
            (v.spriteName.find("bomb_explode") != std::string::npos ||
             v.spriteName.find("chili_powder_explode") != std::string::npos ||
             v.spriteName.find("_explosion") != std::string::npos ||
             v.spriteName.find("bomb_gem_effect") != std::string::npos)) {
            if (v.spriteName.find("ice_bucket_bomb_explode") == std::string::npos) {
                battleShakeTicks_ = std::max(battleShakeTicks_, 12);
            }
        }
        if (allowFlash) {
            if (v.spriteName.find("ice_bucket_bomb_explode") != std::string::npos) {
                screenFlashTicks_ = 20;
                screenFlashMaxTicks_ = 20;
                screenFlashRgb_ = 0x80C8FF00u; // merge_color(c_blue, c_white, 0.5)
            } else if (v.spriteName.find("kettle_bomb_explode") != std::string::npos) {
                screenFlashTicks_ = 20;
                screenFlashMaxTicks_ = 20;
                screenFlashRgb_ = 0x9B30FF00u; // c_purple
            }
        }
    }
    for (auto& v : activeVfx_) ++v.age;
    activeVfx_.erase(
        std::remove_if(activeVfx_.begin(), activeVfx_.end(),
                       [](const ActiveVfx& v) { return v.age >= v.duration; }),
        activeVfx_.end());

    UpdateFlameAutoCollect(input);
    UpdateBattleMusic();
    SyncBattleBgmPauseState();
    HandleBattleSettlementIfNeeded();
}

void FvmGameApp::UpdateBattleMusic() {
    if (!audio_) return;
    const int wave = battle_.GetCurrentWave();
    const bool allowEliteAndBoss = isCustomLabBattle_ || saveData_.eliteUnlocked;
    bool hasLivingBoss = false;
    for (const auto& up : battle_.GetEnemies()) {
        const EnemyBase* e = up.get();
        if (e != nullptr && e->alive && e->isBoss) {
            hasLivingBoss = true;
            break;
        }
    }
    const bool waveIsBoss =
        (wave >= 1 && wave <= static_cast<int>(activeLevelCfg_.waves.size()) &&
         activeLevelCfg_.waves[static_cast<size_t>(wave - 1)].isBoss);

    const BattleWaveProgressInfo wpMusic = SpriteAnimSystem::QueryBattleWaveProgress(battle_);
    int phase = 1;
    if (allowEliteAndBoss && (hasLivingBoss || waveIsBoss || wpMusic.inBossStage) &&
        !activeBattleNode_.bossMusic.empty()) {
        phase = 3;
    } else if (allowEliteAndBoss && activeLevelCfg_.eliteWave > 0 &&
               (wpMusic.inEliteStage || wave > activeLevelCfg_.eliteWave) &&
               !activeBattleNode_.eliteMusic.empty()) {
        phase = 2;
    }

    if (phase != lastMusicPhase_) {
        lastMusicPhase_ = phase;
        std::string track = (phase == 3) ? activeBattleNode_.bossMusic
                          : (phase == 2) ? activeBattleNode_.eliteMusic
                                         : activeBattleNode_.preMusic;
        if (track.empty()) track = "mus_delicious_island_daytime_pre";
        audio_->PlayBgm(track, 0.55f, true);
        if (battleBgmSilencedForPause_) {
            audio_->SetBgmVolume(0.0f);
        }
    }
}

void FvmGameApp::HandleBattleSettlementIfNeeded() {
    if (settlementHandled_ || battle_.GetOutcome() == BattleOutcome::InProgress) return;
    settlementHandled_ = true;
    settlementTimer_ = 0;
    settlementStage_ = 0;
    pauseConfirmMode_ = 0;
    awaitingInitialPlayerPlacement_ = false;
    heldSlotIdx_ = -1;
    holdingShovel_ = false;
    draggingAction_ = false;
    pendingBattleGuideTip_.clear();
    battleGuideTipDelayTicks_ = 0;
    if (battleBgmSilencedForPause_) {
        battleBgmSilencedForPause_ = false;
        if (audio_) {
            const float bgm = std::clamp(progression_.GetConfigFloat(saveData_, "cfg_bgm_vol", 0.85f), 0.0f, 1.0f);
            audio_->SetBgmVolume(bgm);
        }
    }

    if (battle_.GetOutcome() == BattleOutcome::Victory) {
        if (audio_) {
            audio_->StopBgm();
            audio_->PlaySfx("snd_win", 0.95f, 0);
        }
        const std::string& lid = activeBattleNode_.id.empty() ? "cookie_island" : activeBattleNode_.id;
        const std::string mapKey = isCustomLabBattle_
            ? "laboratory"
            : (returnToTowerCake_ ? "tower_cake" : currentMapId_);
        const bool firstClear = (saveData_.clearedLevels.count(lid) == 0);
        const int slotsBefore = progression_.GetMaxDeckSlots(saveData_);
        lastVictoryFirstClear_ = firstClear;
        const int clearSec = static_cast<int>(battle_.GetBattleTick() / 60u);

        progression_.RecordBattleChallengeStats(
            saveData_, lid, battle_.GetFlame(),
            battle_.GetCatLossCount(),
            battle_.GetCardLossCount(),
            clearSec,
            playerSys_.HasUsedWeaponsOrGems());
        lastVictorySummary_ = progression_.ApplyLevelVictoryRewards(saveData_, mapKey, lid, firstClear);
        if (firstClear && lid == "tower_cake_35_3") {
            auto crownIt = saveData_.pcMeta.find("pc_player_crown_version");
            if (crownIt == saveData_.pcMeta.end() || crownIt->second.empty() ||
                crownIt->second == "0.0.0" || crownIt->second == "none") {
                saveData_.pcMeta["pc_player_crown_version"] = "3.2.0";
            }
        }
        if (firstClear && slotsBefore < ProgressionSystem::kAbsoluteMaxDeckSlots &&
            (IsCardSlotUnlockLevelId(lid) || progression_.GetMaxDeckSlots(saveData_) > slotsBefore)) {
            ShowToast("你解锁了一个新的卡槽", 240);
        }
        RebuildAvailableCardPool();
        PersistSave();
    } else {
        if (audio_) {
            audio_->StopBgm();
            audio_->PlaySfx("snd_lose", 0.95f, 0);
        }
    }
}

// ==================== Shared Authentic UI & Card Rendering ====================

void FvmGameApp::DrawRoundedPanel(const Rect& r, uint32_t rgba, float radius, float depth) {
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

void FvmGameApp::DrawCommonButton(
    float cx,
    float cy,
    float scale,
    const std::string& label,
    bool hovered,
    bool pressed,
    float depth,
    double fontSize,
    uint32_t textArgb
) {
    const int frame = pressed ? 2 : (hovered ? 1 : 0);
    const float animS = pressed ? (scale * 0.95f) : (hovered ? (scale * 1.04f) : scale);
    bool drew = sprites_ && sprites_->DrawSprite("spr_common_button", frame, cx, cy,
                                                 animS, animS, 0.0f, ColorRGBA::White(), depth);
    if (!drew) {
        DrawRoundedPanel({cx - 78.0f * animS, cy - 32.0f * animS, 156.0f * animS, 66.0f * animS},
                         hovered ? 0xE89128FFu : 0xCC741AFFu, 14.0f, depth);
    }
    if (text_ && !label.empty()) {
        text_->DrawTextStyled(label, cx, cy + (pressed ? 1.0f : -1.0f), fontSize,
                              textArgb, 146.0 * animS, TextStyleSpec::Button(true),
                              depth - 1.0f, true, true);
    }
}

bool FvmGameApp::TickPlayerHudButtons(const InputState& input) {
    if (!input.leftPressed) return false;
    struct HudBtn { const char* spr; float ox; float oy; float sc; int action; };
    const HudBtn btns[] = {
        {"spr_credits_btn",     405.0f,  35.0f, 1.8f, 0},
        {"spr_fullscreen_btn",  385.0f,  73.0f, 0.9f, 1},
        {"spr_edit_btn",        362.0f, 113.0f, 0.9f, 2},
        {"spr_config_btn",      339.0f, 153.0f, 0.9f, 3},
    };
    for (const auto& b : btns) {
        if (!SpriteBounds(b.spr, 100.0f + b.ox, b.oy, b.sc, b.sc).Contains(input.mouseX, input.mouseY)) {
            continue;
        }
        if (audio_) audio_->PlaySfx("snd_button", 0.80f);
        if (initialized_) PersistSave();
        if (b.action == 0) {
            townPanels_.Open(TownPanelKind::CreditsMenu);
        } else if (b.action == 1) {
            if (savePickerRequestFn_) savePickerRequestFn_("toggle_fullscreen");
        } else if (b.action == 2) {
            townPanels_.Open(TownPanelKind::EditMenu);
        } else {
            townPanels_.Open(TownPanelKind::ConfigMenu);
        }
        return true;
    }
    return false;
}

void FvmGameApp::DrawPlayerHudButtons(float x, float y, float depth) {
    if (!sprites_) return;
    struct HudBtn { const char* spr; float ox; float oy; float sc; };
    const HudBtn btns[] = {
        {"spr_credits_btn",    405.0f,  35.0f, 1.8f},
        {"spr_fullscreen_btn", 385.0f,  73.0f, 0.9f},
        {"spr_edit_btn",       362.0f, 113.0f, 0.9f},
        {"spr_config_btn",     339.0f, 153.0f, 0.9f},
    };
    const bool allowHov = !townPanels_.IsOpen() && !worldMapModalOpen_ && !campPortModalOpen_;
    for (const auto& b : btns) {
        const float bx = x + b.ox;
        const float by = y + b.oy;
        const bool hov = allowHov &&
                         SpriteBounds(b.spr, bx, by, b.sc, b.sc).Contains(lastInput_.mouseX, lastInput_.mouseY);
        sprites_->DrawSprite(b.spr, hov ? 1 : 0, bx, by, b.sc, b.sc, 0.0f,
                             ColorRGBA::White(), depth);
    }
}

void FvmGameApp::DrawLaboratoryEntrance(const InputState& input, float depth, bool allowHover) {
    if (!sprites_) return;
    const Rect labR = SpriteBounds("spr_laboratory_icon", 600.0f, 20.0f, 0.9f, 0.9f);
    const bool hov = allowHover && labR.Contains(input.mouseX, input.mouseY);
    sprites_->DrawSprite("spr_laboratory_icon", 0, 600.0f, 20.0f, 0.9f, 0.9f, 0.0f,
                         ColorRGBA::White(), depth);
    if (hov && !input.lastWasTouch && text_) {
        DrawTooltipBox(654.0f, 142.0f, "实验室工坊", "点击进入自定义关卡 JSON 工坊", depth - 8.0f);
    }
}

void FvmGameApp::DrawPlayerInfoHud(float x, float y, float depth) {
    if (sprites_) {
        sprites_->DrawSprite("spr_player_info_ui", 0, x, y, 0.9f, 0.9f, 0.0f, ColorRGBA::White(), depth);

        const float avX = x + 30.0f;
        const float avY = y + 20.0f;
        const float avSize = 115.0f;
        std::string avatarSpr = "spr_player_character_icon";
        const std::string attire = progression_.GetEquippedPlayerAttire(saveData_);
        if (!attire.empty()) {
            if (const AttireDef* ad = progression_.FindAttire(attire)) {
                if (!ad->icon.empty()) avatarSpr = ad->icon;
            }
        }
        sprites_->DrawSpriteStretched(
            avatarSpr, 0, avX, avY, avSize, avSize,
            ColorRGBA::White(), depth - 1.0f,
            ShaderMode::ClipRRect, avX, avY, avSize, avSize, avSize * 0.5f);

        const int lvFrame = std::clamp(saveData_.playerLevel - 1, 0, 79);
        sprites_->DrawSprite("spr_player_levels", lvFrame, x + 140.0f, y + 38.0f,
                             1.3f, 1.3f, 0.0f, ColorRGBA::White(), depth - 2.0f);
    }
    if (text_) {
        text_->DrawTextStyled("v3.2.0", x + 290.0f, y + 38.0f, 18.0, 0xFFFFF4D2u,
                              160.0, TextStyleSpec::Body(true), depth - 3.0f, true, true);
        const std::string playerName = progression_.GetPlayerName(saveData_);
        text_->DrawTextStyled(playerName, x + 270.0f, y + 75.0f, 20.0, 0xFFFFFFFFu,
                              210.0, TextStyleSpec::Button(true), depth - 3.0f, true, true);

        const uint64_t totalFrames = progression_.GetPlayerTotalTimeFrames(saveData_);
        const unsigned long long hours = static_cast<unsigned long long>(totalFrames / 216000u);
        const unsigned long long minutes = static_cast<unsigned long long>((totalFrames / 3600u) % 60u);
        char timeLine[64];
        std::snprintf(timeLine, sizeof(timeLine), "%llu小时%llu分", hours, minutes);
        text_->DrawTextStyled(timeLine, x + 260.0f, y + 115.0f, 18.0, 0xFFFFE580u,
                              236.0, TextStyleSpec::Body(true), depth - 3.0f, true, true);

        const int lvl = saveData_.playerLevel;
        const char* rank = "不知名冒险家";
        if (lvl >= 60) rank = "巨匠冒险家";
        else if (lvl >= 50) rank = "传奇冒险家";
        else if (lvl >= 40) rank = "很神秘冒险家";
        else if (lvl >= 30) rank = "神秘冒险家";
        else if (lvl >= 20) rank = "资深冒险家";
        else if (lvl >= 10) rank = "新手冒险家";
        text_->DrawTextStyled(rank, x + 235.0f, y + 152.0f, 18.0, 0xFFD9F3FFu,
                              220.0, TextStyleSpec::Body(true), depth - 3.0f, true, true);
    }
    DrawPlayerHudButtons(x, y, depth - 4.0f);
}

void FvmGameApp::DrawConfirmDialog(float cx, float cy, const std::string& title,
                                   const std::string& body, const InputState& input, float depth) {
    if (!renderer_) return;
    DrawRoundedPanel({0.0f, 0.0f, kLogicalWidth, kLogicalHeight}, 0x00000080u, 0.0f, depth - 1.0f);
    if (sprites_) {
        sprites_->DrawSprite("spr_battle_escape_menu", 0, cx, cy, 1.5f, 1.5f, 0.0f,
                             ColorRGBA::White(), depth);
    } else {
        DrawRoundedPanel({cx - 245.0f, cy - 148.0f, 490.0f, 296.0f}, 0x261B12F5u, 24.0f, depth);
    }
    if (text_) {
        text_->DrawTextStyled(title, cx, cy - 112.0f, 26.0, 0xFFFFFFFFu, 320.0,
                              TextStyleSpec::Title(true), depth - 2.0f, true, true);
        text_->DrawTextStyled(body, cx, cy - 30.0f, 20.0, 0xFFFFFFFFu, 420.0,
                              TextStyleSpec::Body(true), depth - 2.0f, true, true);
    }
    const Rect okR{cx - 80.0f - 55.0f, cy + 70.0f - 20.0f, 110.0f, 40.0f};
    const Rect cancelR{cx + 80.0f - 55.0f, cy + 70.0f - 20.0f, 110.0f, 40.0f};
    const bool okHov = okR.Contains(input.mouseX, input.mouseY);
    const bool cancelHov = cancelR.Contains(input.mouseX, input.mouseY);
    DrawCommonButton(cx - 80.0f, cy + 70.0f, 0.75f, "确定", okHov, false, depth - 3.0f, 19.0);
    DrawCommonButton(cx + 80.0f, cy + 70.0f, 0.75f, "取消", cancelHov, false, depth - 3.0f, 19.0);
}

void FvmGameApp::DrawTownBottomDock(float anchorX, float anchorY, float depth, bool interactiveHint) {
    if (!sprites_) return;
    sprites_->DrawSprite("spr_player_menu_bg", 0, anchorX, anchorY, 0.9f, 0.9f, 0.0f, ColorRGBA::White(), depth);
    sprites_->DrawSprite("spr_player_menu_bg_ex", 0, anchorX - 2.0f, anchorY - 0.8f, 0.9f, 0.9f, 0.0f, ColorRGBA::White(), depth);

    struct DockIcon { const char* spr; float ox; float oy; float sc; };
    const DockIcon icons[] = {
        {"spr_info_btn",     -470.0f, -10.0f, 0.40f},
        {"spr_task_btn",     -370.0f,  -5.0f, 0.90f},
        {"spr_craft_btn",    -290.0f,  -5.0f, 0.90f},
        {"spr_cookbook_btn", -207.0f,  -5.0f, 0.90f},
        {"spr_shop_btn",     -127.0f,  -5.0f, 0.90f},
        {"spr_package_btn",   -45.0f,  -5.0f, 0.90f},
        {"spr_quit_btn",       35.0f,  -5.0f, 0.90f},
    };
    const bool allowHov = interactiveHint && !townPanels_.IsOpen() && !worldMapModalOpen_ && !campPortModalOpen_;
    for (const auto& ic : icons) {
        const bool hov = allowHov &&
                         SpriteBounds(ic.spr, anchorX + ic.ox, anchorY + ic.oy, ic.sc, ic.sc)
                             .Contains(lastInput_.mouseX, lastInput_.mouseY);
        sprites_->DrawSprite(ic.spr, hov ? 1 : 0, anchorX + ic.ox, anchorY + ic.oy,
                             ic.sc * (hov ? 1.05f : 1.0f), ic.sc * (hov ? 1.05f : 1.0f),
                             0.0f, ColorRGBA::White(), depth - 1.0f);
    }
    if (cachedTaskTipMode_ != 0 && sprites_ && !townPanels_.IsOpen() &&
        !worldMapModalOpen_ && !campPortModalOpen_ && !islandNoticeOpen_ &&
        !enemyPreviewModalOpen_ && !readyQuitConfirmOpen_ && !readyGuideConfirmOpen_) {
        const Rect taskR = SpriteBounds("spr_task_btn", anchorX - 370.0f, anchorY - 5.0f, 0.90f, 0.90f);
        const float tipX = taskR.CenterX();
        const float tipY = taskR.y - 4.0f;
        sprites_->DrawSprite("spr_task_tip", 0, tipX, tipY, 1.6f, 1.6f, 0.0f,
                             ColorRGBA::White(), depth - 2.0f);
        if (text_) {
            const char* tipText = (cachedTaskTipMode_ == 1) ? "有新任务！" : "有已完成的任务！";
            text_->DrawTextStyled(tipText, tipX, tipY - 34.0f, 17.5, 0xFF234268u, 280.0,
                                  TextStyleSpec::CleanInk(true, 700), depth - 3.0f, true, true);
        }
    }
}

void FvmGameApp::DrawCardWidget(
    const std::string& cardId,
    int shape,
    int star,
    float cx,
    float cy,
    float slotScale,
    float depth,
    bool dimmed,
    bool selected,
    bool hovered,
    bool inBattle,
    bool affordable,
    int cooldownRemaining,
    int maxCooldown,
    const std::string& hotkeyLabel,
    int overrideCost,
    const std::string& iconOverrideCardId,
    int iconOverrideShape
) {
    if (!renderer_) return;
    const CardDef* def = inBattle ? battle_.FindCardDef(cardId) : nullptr;
    if (!def) def = catalog_.FindCard(cardId);
    const int baseCost = def ? def->GetShape(shape).cost[static_cast<size_t>(std::clamp(star, 0, 16))] : 0;
    const int cost = (overrideCost >= 0) ? overrideCost : baseCost;

    const float uiAlpha = (!inBattle && townPanels_.IsOpen())
        ? std::clamp(townPanels_.GetCurrentRenderAlpha(), 0.0f, 1.0f)
        : 1.0f;
    if (uiAlpha <= 0.004f) return;

    const float hoverMul = (hovered && !dimmed && !selected) ? 1.045f : 1.0f;
    const float effScale = slotScale * hoverMul;
    const float r = effScale / 0.33f;
    const float drawCy = selected ? (cy - 6.0f * r) : cy;
    const float cardW = 271.0f * effScale;
    const float cardH = 358.0f * effScale;

    if (selected) {
        const uint32_t selA = static_cast<uint32_t>(std::lround(240.0f * uiAlpha)) & 0xFFu;
        DrawRoundedPanel({cx - cardW * 0.5f - 4.0f, drawCy - cardH * 0.5f - 4.0f, cardW + 8.0f, cardH + 8.0f},
                         0xFFD95200u | selA, 11.0f * r, depth + 1.0f);
    }

    ColorRGBA baseTint = dimmed ? ColorRGBA{0.54f, 0.54f, 0.58f, 1.0f} : ColorRGBA::White();
    baseTint.a *= uiAlpha;
    const std::string slotSpr = CardSlotFrameSprite(cardId);

    // 1. Authentic Card Frame (blue / shop-purple / magic_chicken-black)
    if (sprites_) {
        sprites_->DrawSprite(slotSpr, 0, cx, drawCy, effScale, effScale, 0.0f, baseTint, depth);
    } else {
        DrawRoundedPanel({cx - cardW * 0.5f, drawCy - cardH * 0.5f, cardW, cardH}, 0x7FC8E8FFu, 8.0f, depth);
    }

    // 2. Optically Centered & Auto-Fitted Food Icon (static subimage 0 per upstream obj_card_slot;
    // supports magic_chicken dynamic prev_place_id icon override inside spr_slot_black!)
    const std::string& artCardId = iconOverrideCardId.empty() ? cardId : iconOverrideCardId;
    const int artShape = (iconOverrideShape >= 0) ? iconOverrideShape : shape;
    const std::string foodSpr = CardSpriteName(artCardId, artShape);
    if (sprites_) {
        const SpriteMeta* sm = sprites_->FindSprite(foodSpr);
        const int animFrame = 0;
        if (sm && !sm->frames.empty()) {
            const SpriteFrameMeta& fm = sm->frames[0];
            float iconScale = 0.88f * r;
            if (fm.w > 0 && fm.h > 0) {
                const float maxArtW = 68.0f * r;
                const float maxArtH = 65.0f * r;
                iconScale = std::min(iconScale, std::min(maxArtW / static_cast<float>(fm.w),
                                                         maxArtH / static_cast<float>(fm.h)));
                const float visH = static_cast<float>(fm.h) * iconScale;
                const float targetBottomY = (visH < 32.0f * r) ? (drawCy + 14.0f * r) : (drawCy + 23.0f * r);
                const float targetCenterY = targetBottomY - visH * 0.5f;

                const float drawX = cx - (static_cast<float>(fm.trimOffsetX) + static_cast<float>(fm.w) * 0.5f -
                                          static_cast<float>(sm->originX)) * iconScale;
                const float drawY = targetCenterY - (static_cast<float>(fm.trimOffsetY) + static_cast<float>(fm.h) * 0.5f -
                                                     static_cast<float>(sm->originY)) * iconScale;
                sprites_->DrawSprite(foodSpr, animFrame, drawX, drawY,
                                     iconScale, iconScale, 0.0f, baseTint, depth - 1.0f);
            } else {
                sprites_->DrawSprite(foodSpr, animFrame, cx, drawCy + 17.0f * r,
                                     0.85f * r, 0.85f * r, 0.0f, baseTint, depth - 1.0f);
            }
        }
    }

    // 3. Top-Left Star Level Badge (spr_star_slot 1..16)
    if (sprites_ && star > 0) {
        sprites_->DrawSprite("spr_star_slot", std::clamp(star - 1, 0, 15),
                             cx - 28.0f * r, drawCy - 42.0f * r,
                             0.76f * r, 0.76f * r, 0.0f, baseTint, depth - 2.0f);
    }

    // 4. Mini Flame Icon + Crisp Tabular Price Number in Bottom White Strip
    if (sprites_) {
        sprites_->DrawSprite("spr_flame", 0, cx - 25.0f * r, drawCy + 43.0f * r,
                             0.28f * r, 0.28f * r, 0.0f, baseTint, depth - 2.0f);
    }
    if (text_) {
        char costBuf[16];
        std::snprintf(costBuf, sizeof(costBuf), "%d", cost);
        const bool okCost = (!inBattle || affordable);
        uint32_t priceColor = dimmed ? 0xFF332820u : (okCost ? 0xFF1F1208u : 0xFFD11919u);
        TextStyleSpec costStyle = TextStyleSpec::CardCost(okCost);
        if (uiAlpha < 0.99f) {
            priceColor = ScaleArgbAlpha8Step(priceColor, uiAlpha);
            if (costStyle.outlineArgb != 0u) costStyle.outlineArgb = ScaleArgbAlpha8Step(costStyle.outlineArgb, uiAlpha);
            if (costStyle.shadowArgb != 0u) costStyle.shadowArgb = ScaleArgbAlpha8Step(costStyle.shadowArgb, uiAlpha);
        }
        text_->DrawTextStyled(costBuf, cx + 6.0f * r, drawCy + 43.5f * r,
                              std::max(14.0, 20.5 * static_cast<double>(r)),
                              priceColor, 68.0 * r, costStyle,
                              depth - 3.0f, true, true);
    }

    // 5. Battle overlays: Unaffordable veil, Two-tone Cooldown Curtain + Live Countdown, & PC Hotkey
    if (inBattle) {
        const float left = cx - cardW * 0.5f;
        const float top = drawCy - cardH * 0.5f;

        if (cooldownRemaining > 0 && maxCooldown > 0) {
            const float curtainH = cardH - 22.0f * r;
            const float progress = std::clamp(
                static_cast<float>(cooldownRemaining) / static_cast<float>(maxCooldown), 0.0f, 1.0f);
            const float darkH = curtainH * progress;

            if (curtainH - darkH > 0.5f) {
                SpriteDrawCmd topVeil{};
                topVeil.x = left; topVeil.y = top;
                topVeil.w = cardW; topVeil.h = curtainH - darkH;
                topVeil.color = {0.0f, 0.0f, 0.0f, 0.40f};
                topVeil.depth = depth - 4.0f;
                renderer_->Submit(topVeil);
            }
            SpriteDrawCmd botVeil{};
            botVeil.x = left; botVeil.y = top + (curtainH - darkH);
            botVeil.w = cardW; botVeil.h = darkH;
            botVeil.color = {0.0f, 0.0f, 0.0f, 0.72f};
            botVeil.depth = depth - 4.0f;
            renderer_->Submit(botVeil);

            if (text_) {
                const float secLeft = static_cast<float>(cooldownRemaining) / 60.0f;
                char cdBuf[24];
                if (secLeft < 2.0f) {
                    std::snprintf(cdBuf, sizeof(cdBuf), "%.1f", secLeft);
                } else {
                    std::snprintf(cdBuf, sizeof(cdBuf), "%d", static_cast<int>(std::ceil(secLeft)));
                }
                text_->DrawTextStyled(cdBuf, cx, drawCy - 4.0f * r, 24.0 * r,
                                      0xFFFFFFFFu, 80.0 * r, TextStyleSpec::HudDigit(true),
                                      depth - 5.0f, true, true);
            }
        } else if (!affordable || selected) {
            SpriteDrawCmd veil{};
            veil.x = left; veil.y = top;
            veil.w = cardW; veil.h = cardH - 24.0f * r;
            veil.color = {0.0f, 0.0f, 0.0f, selected ? 0.28f : 0.44f};
            veil.depth = depth - 4.0f;
            renderer_->Submit(veil);
        }

        if (!hotkeyLabel.empty() && sprites_ && text_) {
            sprites_->DrawSprite("spr_hotkey_prompt", 0, cx + 32.0f * r, drawCy - 46.0f * r,
                                 0.92f * r, 0.92f * r, 0.0f, ColorRGBA::White(), depth - 5.0f);
            const double hkFont = (hotkeyLabel.size() > 1 ? 10.5 : 14.0) * static_cast<double>(r);
            text_->DrawTextStyled(hotkeyLabel, cx + 32.0f * r, drawCy - 46.0f * r, hkFont,
                                  0xFF221408u, 32.0 * r, TextStyleSpec::InkOnLight(true),
                                  depth - 6.0f, true, true);
        }
    }
}

void FvmGameApp::DrawTooltipBox(float anchorX, float anchorY, const std::string& title,
                                const std::string& body, float depth) {
    if (!text_) return;
    float tw = 0.0f, th = 0.0f, bw = 0.0f, bh = 0.0f;
    text_->MeasureText(title, 22.0, 380.0, TextStyleSpec::Button(false), tw, th);
    if (!body.empty()) {
        text_->MeasureText(body, 18.5, 380.0, TextStyleSpec::Body(false), bw, bh);
    }
    const float boxW = std::clamp(std::max(tw, bw) + 32.0f, 180.0f, 420.0f);
    const float boxH = th + (body.empty() ? 0.0f : (bh + 8.0f)) + 26.0f;
    const float x = std::clamp(anchorX - boxW * 0.5f, 18.0f, kLogicalWidth - boxW - 18.0f);
    const float y = std::clamp(anchorY - boxH - 16.0f, 16.0f, kLogicalHeight - boxH - 16.0f);

    DrawRoundedPanel({x - 2.0f, y - 2.0f, boxW + 4.0f, boxH + 4.0f}, 0xE6B86ACC, 13.0f, depth);
    DrawRoundedPanel({x, y, boxW, boxH}, 0x1A120CF2u, 12.0f, depth - 0.5f);
    text_->DrawTextStyled(title, x + 16.0f, y + 11.0f, 22.0, 0xFFFFDF7Eu, boxW - 32.0,
                          TextStyleSpec::Button(false), depth - 1.0f);
    if (!body.empty()) {
        text_->DrawTextStyled(body, x + 16.0f, y + 15.0f + th, 18.5, 0xFFF4EFE6u, boxW - 32.0,
                              TextStyleSpec::Body(false), depth - 1.0f);
    }
}

// ==================== Master Render Dispatch ====================

void FvmGameApp::Render() {
    if (!renderer_ || !initialized_) return;
    if (sprites_) sprites_->BeginFrame();
    if (text_) text_->BeginFrame();
    switch (room_) {
        case RoomId::Menu:      RenderMenu(); break;
        case RoomId::Map:       RenderMap(); break;
        case RoomId::TowerCake: RenderTowerCake(); break;
        case RoomId::Ready:     RenderReady(); break;
        case RoomId::Battle:    RenderBattle(); break;
        default:                RenderMenu(); break;
    }

    // Active Modal Overlays
    if (campPortModalOpen_) {
        RenderCampPortModal();
    }
    if (worldMapModalOpen_) {
        RenderWorldMapModal();
    }
    if (townPanels_.IsOpen()) {
        townPanels_.Render(lastInput_, appTick_);
    }
    if (islandNoticeOpen_) {
        RenderIslandNotice();
    }

    // Global floating toast notice
    if (statusBannerTimer_ > 0 && text_ && !statusBanner_.empty()) {
        const float fade = std::clamp(static_cast<float>(statusBannerTimer_) / 18.0f, 0.0f, 1.0f);
        float tw = 0.0f, th = 0.0f;
        text_->MeasureText(statusBanner_, 24.0, 1080.0, TextStyleSpec::Button(true), tw, th);
        const float bw = std::clamp(tw + 56.0f, 280.0f, 1140.0f);
        const float bh = std::max(50.0f, th + 20.0f);
        const float bx = (kLogicalWidth - bw) * 0.5f;
        const float by = (room_ == RoomId::Battle) ? 980.0f : 96.0f;
        const uint32_t borderA = static_cast<uint32_t>(220.0f * fade);
        const uint32_t bgA = static_cast<uint32_t>(232.0f * fade);
        DrawRoundedPanel({bx - 2.0f, by - 2.0f, bw + 4.0f, bh + 4.0f}, (0xF2C15E00u | borderA), 18.0f, -850.0f);
        DrawRoundedPanel({bx, by, bw, bh}, (0x21150B00u | bgA), 16.0f, -851.0f);
        text_->DrawTextStyled(statusBanner_, 960.0f, by + bh * 0.5f, 23.0, 0xFFFFE794u,
                              bw - 36.0, TextStyleSpec::Button(true), -852.0f, true, true);
    }

    if (showPerfBadge_ && text_) {
        char perf[160];
        const double vramMb = sprites_ ? (static_cast<double>(sprites_->GetCurrentVramBytes()) / (1024.0 * 1024.0)) : 0.0;
        const size_t asyncPages = sprites_ ? sprites_->GetAsyncDecodedPageCount() : 0;
        std::snprintf(perf, sizeof(perf), "%.0f FPS · DC %u · Quads %u · VRAM %.0f MB · AsyncPages %zu",
                      currentFps_, renderer_->GetLastFrameDrawCalls(),
                      renderer_->GetLastFrameQuadCount(), vramMb, asyncPages);
        float tw = 0.0f, th = 0.0f;
        text_->MeasureText(perf, 16.5, 760.0, TextStyleSpec::Body(false), tw, th);
        const float bgW = std::max(320.0f, tw + 24.0f);
        const float bgH = 32.0f;
        const float bgX = 18.0f;
        const float bgY = 1040.0f;
        DrawRoundedPanel({bgX, bgY, bgW, bgH}, 0x00000090u, 9.0f, -900.0f);
        text_->DrawTextAligned(perf, bgX + bgW * 0.5f, bgY + bgH * 0.5f, 16.5, 0xFFE6F2FFu, 760.0,
                               TextStyleSpec::Body(true), 0.5f, 0.5f, -901.0f);
    }

    // GuiStack room_transition_draw: black fade-out (0.22s p^2) -> switch -> fade-in (0.30s (1-p)^3)
    const float transAlpha = GetRoomTransitionAlpha();
    if (transAlpha > 0.002f) {
        SpriteDrawCmd fade{};
        fade.x = 0.0f; fade.y = 0.0f;
        fade.w = kLogicalWidth; fade.h = kLogicalHeight;
        fade.color = {0.0f, 0.0f, 0.0f, transAlpha};
        fade.depth = -950.0f;
        renderer_->Submit(fade);
    } else if (GetUiAnimLevel() >= 1 && roomFadeTicks_ > 0) {
        const float a = static_cast<float>(roomFadeTicks_) / 14.0f;
        SpriteDrawCmd fade{};
        fade.x = 0.0f; fade.y = 0.0f;
        fade.w = kLogicalWidth; fade.h = kLogicalHeight;
        fade.color = {0.05f, 0.04f, 0.03f, a * 0.75f};
        fade.depth = -950.0f;
        renderer_->Submit(fade);
    }

    renderer_->EndFrame();
}

// ==================== Room 1: Main Menu (Delicious Town) ====================

void FvmGameApp::RenderMenu() {
    renderer_->BeginFrame(0.08f, 0.16f, 0.25f, 1.0f);
    if (sprites_) {
        sprites_->DrawSpriteStretched("spr_town", 0, 0.0f, 0.0f, kLogicalWidth, kLogicalHeight,
                                      {0.42f, 0.46f, 0.54f, 1.0f}, 110.0f);
        sprites_->DrawSprite("spr_town", 0, 96.0f, 0.0f, 1.0f, 1.0f, 0.0f, ColorRGBA::White(), 100.0f);

        const float bob = std::sin(static_cast<float>(appTick_) * 0.045f) * 7.0f;
        sprites_->DrawSprite("spr_game_logo", 0, 960.0f, 244.0f + bob, 0.70f, 0.70f, 0.0f,
                             ColorRGBA::White(), -5.0f);
    }

    const bool allowTopHov = !townPanels_.IsOpen() && !worldMapModalOpen_ &&
                             !campPortModalOpen_ && !islandNoticeOpen_;
    if (allowTopHov) {
        for (const auto& b : kTownBuildingHotspots) {
            const Rect r{b.x, b.y, b.w, b.h};
            if (!r.Contains(lastInput_.mouseX, lastInput_.mouseY)) continue;
            const float pulse = 0.5f + 0.5f * std::sin(static_cast<float>(appTick_) * 0.12f);
            const uint32_t glowAlpha = static_cast<uint32_t>(36.0f + 26.0f * pulse);
            DrawRoundedPanel({r.x + 4.0f, r.y + 4.0f, r.w - 8.0f, r.h - 8.0f},
                             0xF6C85A00u | glowAlpha, 20.0f, 2.0f);
            DrawRoundedPanel({r.x + 18.0f, r.y + 18.0f, r.w - 36.0f, r.h - 36.0f},
                             0xE29E2B00u | (glowAlpha / 2u), 16.0f, 1.5f);

            char plaque[96];
            std::snprintf(plaque, sizeof(plaque), "★ %s · 点击进入", b.name);
            float tw = 0.0f, th = 0.0f;
            if (text_) {
                text_->MeasureText(plaque, 20.0, 360.0, TextStyleSpec::CleanInk(true, 700), tw, th);
            }
            const float pw = std::max(190.0f, tw + 44.0f);
            const float ph = 44.0f;
            const float px = std::clamp(r.CenterX(), pw * 0.5f + 12.0f,
                                        kLogicalWidth - pw * 0.5f - 12.0f);
            const float py = std::max(32.0f, r.y - 26.0f);
            DrawRoundedPanel({px - pw * 0.5f - 3.0f, py - ph * 0.5f - 3.0f, pw + 6.0f, ph + 6.0f},
                             0x4A2C0EF5u, 12.0f, -24.0f);
            DrawRoundedPanel({px - pw * 0.5f, py - ph * 0.5f, pw, ph},
                             0xF6C85AF5u, 10.0f, -25.0f);
            DrawRoundedPanel({px - pw * 0.5f + 6.0f, py - ph * 0.5f + 5.0f, pw - 12.0f, 4.0f},
                             0xFFE7A8C0u, 2.0f, -26.0f);
            if (text_) {
                text_->DrawTextStyled(plaque, px, py, 20.0, 0xFF3A210Cu, pw - 16.0,
                                      TextStyleSpec::CleanInk(true, 700), -27.0f, true, true);
            }
        }
    }

    DrawPlayerInfoHud(100.0f, 0.0f, -15.0f);

    // EventEntranceList laboratory icon at (600, 20), scale 0.9, no backing box.
    DrawLaboratoryEntrance(lastInput_, -15.0f, allowTopHov);

    // Top-Right World Map Entrance (x=1670, y=80)
    if (sprites_) {
        const bool mapHov = allowTopHov &&
                            SpriteBounds("spr_world_map_button", 1670.0f, 80.0f, 0.9f, 0.9f)
                                .Contains(lastInput_.mouseX, lastInput_.mouseY);
        sprites_->DrawSprite("spr_world_map_button", mapHov ? 1 : 0, 1670.0f, 80.0f,
                             0.9f, 0.9f, 0.0f, ColorRGBA::White(), -15.0f);
        sprites_->DrawSprite("spr_map_name_display", 0, 1670.0f, 165.0f,
                             0.9f, 0.9f, 0.0f, ColorRGBA::White(), -16.0f);
        if (text_) {
            text_->DrawTextStyled("美味镇", 1670.0f, 167.0f, 19.5, 0xFFFFF8E8u,
                                  185.0, TextStyleSpec::Button(true), -17.0f, true, true);
        }
    }

    // Start Game Button at (1355, 820) scale 0.22
    if (sprites_) {
        const Rect startR = SpriteBounds("spr_startgame_button", 1355.0f, 820.0f, 0.22f, 0.22f);
        const bool hov = allowTopHov && startR.Contains(lastInput_.mouseX, lastInput_.mouseY);
        const float pulse = hov ? 0.232f : (0.22f + 0.004f * std::sin(static_cast<float>(appTick_) * 0.08f));
        sprites_->DrawSprite("spr_startgame_button", 0, 1355.0f, 820.0f,
                             pulse, pulse, 0.0f, ColorRGBA::White(), -20.0f);
        if (hov) {
            sprites_->DrawSprite("spr_button_shader", 0, 1355.0f, 820.0f,
                                 1.8f, 1.8f, 0.0f, {1.0f, 1.0f, 1.0f, 0.32f}, -21.0f);
        }
    }

    DrawTownBottomDock(1710.0f, 1076.0f, -15.0f, true);
}

// ==================== Room 2: All 7 Overland World Maps ====================

void FvmGameApp::RenderMap() {
    renderer_->BeginFrame(0.08f, 0.24f, 0.44f, 1.0f);
    const WorldMapDef* mapDef = catalog_.FindMap(currentMapId_);
    const std::string mapSpr = (mapDef && !mapDef->mapSprite.empty()) ? mapDef->mapSprite : "spr_delicious_islands";
    const std::string mapTitle = mapDef ? mapDef->mapName : "美味岛";

    if (sprites_) {
        sprites_->DrawSpriteStretched(mapSpr, 0, 0.0f, 0.0f, kLogicalWidth, kLogicalHeight,
                                      {0.52f, 0.62f, 0.74f, 1.0f}, 110.0f);
        sprites_->DrawSprite(mapSpr, 0, 960.0f, 540.0f, 1.0f, 1.0f, 0.0f,
                             ColorRGBA::White(), 100.0f);
    }

    const bool allowHov = !townPanels_.IsOpen() && !worldMapModalOpen_ && !campPortModalOpen_ &&
                          !islandNoticeOpen_;

    // Top-Left Player Info + EventEntranceList laboratory icon (no custom capsule controls).
    DrawPlayerInfoHud(100.0f, 0.0f, -30.0f);
    DrawLaboratoryEntrance(lastInput_, -30.0f, allowHov);
    const bool sandboxAll = progression_.IsShowcaseUnlocked(saveData_, catalog_);

    // Top-Right World Map Switcher Button
    if (sprites_) {
        const bool mapHov = allowHov &&
                            SpriteBounds("spr_world_map_button", 1670.0f, 80.0f, 0.9f, 0.9f)
                                .Contains(lastInput_.mouseX, lastInput_.mouseY);
        sprites_->DrawSprite("spr_world_map_button", mapHov ? 1 : 0, 1670.0f, 80.0f,
                             0.9f, 0.9f, 0.0f, ColorRGBA::White(), -30.0f);
        sprites_->DrawSprite("spr_map_name_display", 0, 1670.0f, 165.0f,
                             0.9f, 0.9f, 0.0f, ColorRGBA::White(), -31.0f);
        if (text_) {
            text_->DrawTextStyled(mapTitle, 1670.0f, 167.0f, 21.0, 0xFFFFF8E8u,
                                  185.0, TextStyleSpec::Button(true), -32.0f, true, true);
        }
    }

    // Render all chapter level bubbles cleanly
    int hoveredNode = -1;
    for (size_t i = 0; i < activeMapNodes_.size(); ++i) {
        const auto& n = activeMapNodes_[i];
        const float dx = lastInput_.mouseX - n.buttonX;
        const float dy = lastInput_.mouseY - n.buttonY;
        const bool hov = allowHov && ((dx * dx + dy * dy) <= (72.0f * 72.0f));
        if (hov) hoveredNode = static_cast<int>(i);

        const bool isCampFacility = (n.id == "camp_shop" || n.id == "camp_port");
        const bool isSpecialFacility = (n.id == "tower_cake" || isCampFacility);
        const bool unlocked = (n.id == "tower_cake")
            ? IsChapterAccessible("tower_cake")
            : (isCampFacility || sandboxAll ||
               progression_.IsLevelNodeUnlocked(saveData_, currentMapId_, n.id, catalog_));

        const bool selected = (static_cast<int>(i) == selectedNodeIdx_);
        const bool cleared = !isSpecialFacility && (saveData_.clearedLevels.count(n.id) > 0);
        const float bob = selected ? (std::sin(static_cast<float>(appTick_) * 0.10f) * 3.5f) : 0.0f;
        const float sc = hov ? 0.305f : (selected ? 0.292f : 0.28f);
        const ColorRGBA tint = unlocked ? ColorRGBA::White() : ColorRGBA{0.52f, 0.52f, 0.56f, 1.0f};

        if (sprites_) {
            sprites_->DrawSprite(n.buttonSprite, n.buttonIndex, n.buttonX, n.buttonY + bob,
                                 sc, sc, 0.0f, tint, -20.0f);
            if (unlocked && (hov || selected)) {
                float shX = n.buttonX;
                float shY = n.buttonY + 5.0f + bob;
                if (currentMapId_ == "volcanic_island") shY -= 2.0f;
                if (IsSpecialShaderOffsetBossLevel(n.id)) {
                    shX += 5.0f;
                    shY += 5.0f;
                }
                sprites_->DrawSprite("spr_button_shader_2", 0, shX, shY,
                                     1.8f, 1.8f, 0.0f, {1.0f, 1.0f, 1.0f, hov ? 0.34f : 0.20f}, -21.0f);
            }
            if (cleared) {
                sprites_->DrawSprite("spr_clearance_icon", 0,
                                     n.buttonX + 18.0f, n.buttonY + 14.0f + bob,
                                     0.78f, 0.78f, 0.0f,
                                     hardMode_ ? ColorRGBA{1.0f, 0.72f, 0.65f, 1.0f} : ColorRGBA::White(), -23.0f);
            }
        }
    }

    if (currentMapId_ == "delicious_island" && saveData_.playerLevel == 6 &&
        saveData_.eliteUnlocked && text_) {
        const auto mIt = saveData_.settings.find("pc_mario_mouse_killed");
        const auto aIt = saveData_.settings.find("pc_arno_killed");
        const int marioDone = (mIt != saveData_.settings.end() && mIt->second) ? 1 : 0;
        const int arnoDone = (aIt != saveData_.settings.end() && aIt->second) ? 1 : 0;
        char templeTip[256];
        std::snprintf(templeTip, sizeof(templeTip),
                      "神殿解锁条件\n"
                      "在曲奇岛、色拉岛陆或色拉岛水中任选一关通关（%d/1）\n"
                      "在慕斯岛、香槟岛陆或香槟岛水中任选一关通关（%d/1）",
                      marioDone, arnoDone);
        DrawRoundedPanel({518.0f, 558.0f, 520.0f, 92.0f}, 0x00000088u, 8.0f, -24.0f);
        text_->DrawTextStyled(templeTip, 528.0f, 566.0f, 18.0, 0xFFFFFFFFu, 500.0,
                              TextStyleSpec::Body(false), -25.0f);
    }

    if (currentMapId_ == "thunder_snowy" && text_) {
        for (const auto& n : activeMapNodes_) {
            if (n.id == "camp_shop") continue;
            const bool selectedNode = (selectedNodeIdx_ >= 0 &&
                selectedNodeIdx_ < static_cast<int>(activeMapNodes_.size()) &&
                &n == &activeMapNodes_[static_cast<size_t>(selectedNodeIdx_)]);
            const float bob = selectedNode ? (std::sin(static_cast<float>(appTick_) * 0.10f) * 3.5f) : 0.0f;
            float tw = 0.0f, th = 0.0f;
            text_->MeasureText(n.name, 16.5, 200.0, TextStyleSpec::Body(true), tw, th);
            const float pw = std::clamp(tw + 22.0f, 86.0f, 214.0f);
            const float ph = 28.0f;
            const float px = std::clamp(n.buttonX, pw * 0.5f + 8.0f, kLogicalWidth - pw * 0.5f - 8.0f);
            const float py = n.buttonY + bob + 56.0f;
            DrawRoundedPanel({px - pw * 0.5f - 1.5f, py - ph * 0.5f - 1.5f, pw + 3.0f, ph + 3.0f},
                             0xD9B47AFFu, 9.0f, -24.0f);
            DrawRoundedPanel({px - pw * 0.5f, py - ph * 0.5f, pw, ph},
                             0x102844DCu, 7.5f, -25.0f);
            text_->DrawTextAligned(n.name, px, py, 16.5, 0xFFF2FAFFu, 200.0,
                                   TextStyleSpec::Body(true), 0.5f, 0.5f, -26.0f);
        }
    }

    if (allowHov && currentMapId_ == "explore_camp") {
        bool tipDone = false;
        auto tipIt = saveData_.pcMeta.find("camp_port_tip_done");
        if (tipIt != saveData_.pcMeta.end()) {
            tipDone = (tipIt->second == "1" || tipIt->second == "true" || tipIt->second == "True");
        }
        if (!tipDone) {
            for (const auto& n : activeMapNodes_) {
                if (n.id != "camp_port") continue;
                const std::string tip = "点击这里前往其他地图";
                float tw = 0.0f, th = 0.0f;
                float boxW = 280.0f;
                if (text_) {
                    text_->MeasureText(tip, 20.0, 480.0, TextStyleSpec::Body(true), tw, th);
                    boxW = std::max(160.0f, tw + 32.0f);
                }
                constexpr float boxH = 40.0f;
                const float btnTop = n.buttonY - 78.0f;
                const float boxBottom = btnTop - 12.0f;
                const float boxTop = boxBottom - boxH;
                const float bx = n.buttonX - boxW * 0.5f;
                DrawRoundedPanel({bx, boxTop, boxW, boxH}, 0x00000099u, 3.0f, -24.0f);
                if (renderer_) {
                    SpriteDrawCmd tail{};
                    tail.x = n.buttonX;
                    tail.y = boxBottom - 1.0f;
                    tail.w = 15.0f;
                    tail.h = 15.0f;
                    tail.originX = 0.5f;
                    tail.originY = 0.5f;
                    tail.rotationRad = 0.78539816f;
                    tail.color = {0.0f, 0.0f, 0.0f, 0.6f};
                    tail.depth = -24.5f;
                    renderer_->Submit(tail);
                }
                if (text_) {
                    text_->DrawTextStyled(tip, n.buttonX, (boxTop + boxBottom) * 0.5f, 20.0,
                                          0xFFFFFFFFu, boxW, TextStyleSpec::Body(true),
                                          -25.0f, true, true);
                }
            }
        }
    }

    DrawTownBottomDock(1710.0f, 1076.0f, -25.0f, true);

    if (hoveredNode >= 0 && hoveredNode < static_cast<int>(activeMapNodes_.size()) && !lastInput_.lastWasTouch) {
        const auto& n = activeMapNodes_[static_cast<size_t>(hoveredNode)];
        std::string title = (n.id == "tower_cake") ? "魔塔蛋糕（71层爬塔挑战）"
                          : (n.id == "camp_shop")  ? "探险营地商店（兑换番外转职）"
                          : (n.id == "camp_port")  ? "探险港口（前往沙漠之旅）"
                                                   : (n.name + (hardMode_ ? " [困难模式]" : "（点击挑战）"));
        std::string desc = (n.id == "tower_cake") ? "高初始火苗限时攻坚战，赢取一转/二转进化配方！"
                         : (n.id == "camp_shop")  ? "使用补给币与营地金币解锁强力番外卡片进化形态"
                         : (n.id == "camp_port")  ? "扬帆远航前往第八章【沙漠之旅】"
                                                  : catalog_.FindLevelDescription(n.id);
        if (desc.empty()) desc = "点击关卡气泡进入备战选卡室";
        DrawTooltipBox(n.buttonX, n.buttonY - 62.0f, title, desc, -60.0f);
    }
}

// ==================== Room 2b: Magic Tower Cake (71 Nodes / 142 Levels) ====================

void FvmGameApp::RenderTowerCake() {
    renderer_->BeginFrame(0.10f, 0.08f, 0.14f, 1.0f);
    if (sprites_) {
        sprites_->DrawSprite("spr_tower_cake_bg", 0, 976.0f, 540.0f, 0.906f, 0.906f, 0.0f,
                             ColorRGBA::White(), 80.0f);
    }

    const int totalPages = std::max(1, (static_cast<int>(towerNodes_.size()) + 14) / 15);
    towerPage_ = std::clamp(towerPage_, 1, totalPages);

    if (text_) {
        text_->DrawTextStyled("魔塔关卡列表", 326.0f, 125.0f, 24.0, 0xFFFFE58Au,
                              260.0, TextStyleSpec::Title(true), -15.0f, true, true);
    }

    // Difficulty follows ConfigMenu's 4-tier setting; no custom header pill.

    // Close X button at (1786, 68)
    if (sprites_) {
        const bool clHov = Rect{1746.0f, 28.0f, 80.0f, 80.0f}.Contains(lastInput_.mouseX, lastInput_.mouseY);
        sprites_->DrawSprite("spr_closemenu_btn", clHov ? 1 : 0, 1786.0f, 68.0f,
                             clHov ? 1.65f : 1.50f, clHov ? 1.65f : 1.50f, 0.0f, ColorRGBA::White(), -25.0f);
    }

    // Left 15-row paginated floor selector (bottom-to-top tower climb!)
    for (int i = 0; i < 15; ++i) {
        const int idx = (towerPage_ - 1) * 15 + i;
        if (idx >= static_cast<int>(towerNodes_.size())) break;
        const auto& node = towerNodes_[static_cast<size_t>(idx)];
        const float bx = 328.0f;
        const float by = 978.0f - static_cast<float>(i) * 56.0f;
        const bool sel = (idx == towerSelectedIdx_);
        const bool hov = Rect{148.0f, by - 27.0f, 360.0f, 54.0f}.Contains(lastInput_.mouseX, lastInput_.mouseY);
        const bool cleared = (saveData_.clearedLevels.count(node.id) > 0);

        if (sprites_) {
            sprites_->DrawSprite("spr_tower_cake_level_btn", (sel || hov) ? 1 : 0, bx, by,
                                 1.8f, 1.72f, 0.0f, ColorRGBA::White(), -15.0f);
            if (cleared) {
                sprites_->DrawSprite("spr_clearance_icon", 0, bx + 150.0f, by, 0.56f, 0.56f, 0.0f,
                                     ColorRGBA::White(), -18.0f);
            }
        }
        if (text_) {
            char floorTag[32];
            if (node.id == "tower_cake_35_3") {
                std::snprintf(floorTag, sizeof(floorTag), "35-3");
            } else {
                std::snprintf(floorTag, sizeof(floorTag), "%d-%d",
                              (idx / 2) + 1, (idx % 2) + 1);
            }
            text_->DrawTextStyled(floorTag, bx, by, 19.5,
                                  sel ? 0xFFFFE57Eu : 0xFFFFF8ECu, 110.0,
                                  TextStyleSpec::HudDigit(true), -17.0f, true, true);
        }
    }

    // Bottom-left pagination bar (y = 1035)
    if (sprites_) {
        sprites_->DrawSprite("spr_tower_cake_page_set_btn", 0, 226.0f, 1035.0f, 1.0f, 1.0f, 0.0f, ColorRGBA::White(), -15.0f);
        sprites_->DrawSprite("spr_tower_cake_page_btn", 0, 281.0f, 1035.0f, 1.0f, 1.0f, 0.0f, ColorRGBA::White(), -15.0f);
        sprites_->DrawSprite("spr_tower_cake_page_btn", 0, 371.0f, 1035.0f, -1.0f, 1.0f, 0.0f, ColorRGBA::White(), -15.0f);
        sprites_->DrawSprite("spr_tower_cake_page_set_btn", 0, 426.0f, 1035.0f, -1.0f, 1.0f, 0.0f, ColorRGBA::White(), -15.0f);
    }
    if (text_) {
        char pgStr[32];
        std::snprintf(pgStr, sizeof(pgStr), "%d / %d", towerPage_, totalPages);
        text_->DrawTextStyled(pgStr, 326.0f, 1035.0f, 21.0, 0xFFFFFFFFu, 110.0,
                              TextStyleSpec::HudDigit(true), -17.0f, true, true);
    }

    // Selected Floor Map Thumbnail, Metadata, Enemy Lineup & Evolution Rewards
    if (!towerNodes_.empty() && towerSelectedIdx_ >= 0 && towerSelectedIdx_ < static_cast<int>(towerNodes_.size())) {
        const auto& node = towerNodes_[static_cast<size_t>(towerSelectedIdx_)];
        if (towerPreviewValid_ && sprites_ && !towerPreviewCfg_.mapSprite.empty()) {
            sprites_->DrawSpriteStretched(towerPreviewCfg_.mapSprite, 0,
                                          542.0f, 160.0f, 510.0f, 192.0f,
                                          ColorRGBA::White(), -12.0f,
                                          ShaderMode::ClipRRect, 542.0f, 160.0f, 510.0f, 192.0f, 14.0f);
        }

        if (text_) {
            const std::string title = node.name;
            const std::string timeStr = (towerPreviewValid_ && towerPreviewCfg_.timeFeature == LevelTimeFeature::Night)
                ? "黑夜关卡" : "白天关卡";
            const int mins = towerPreviewValid_ && towerPreviewCfg_.timeLimitSec > 0.0f
                ? std::max(1, static_cast<int>(towerPreviewCfg_.timeLimitSec / 60.0f))
                : 5;
            char limitStr[32];
            std::snprintf(limitStr, sizeof(limitStr), "%d分钟", mins);

            text_->DrawTextStyled(title, 1168.0f, 176.0f, 19.5, 0xFFFFE584u, 150.0, TextStyleSpec::Button(false), -16.0f);
            text_->DrawTextStyled(timeStr, 1168.0f, 221.0f, 18.5, 0xFFFFF8ECu, 150.0, TextStyleSpec::Body(false), -16.0f);
            text_->DrawTextStyled("争分夺秒", 1168.0f, 266.0f, 18.5, 0xFFFFE596u, 150.0, TextStyleSpec::Body(false), -16.0f);
            text_->DrawTextStyled(limitStr, 1168.0f, 311.0f, 18.5, 0xFFD8F0FFu, 150.0, TextStyleSpec::Body(false), -16.0f);
        }

        // Evolution Card Rewards on top-right of Tower Cake panel
        if (const MapNodeMeta* meta = progression_.FindMapNodeMeta(node.id)) {
            for (size_t r = 0; r < meta->shapeRewards.size() && r < 3; ++r) {
                const auto& rw = meta->shapeRewards[r];
                int rwStar = 0, rwSh = 0, rwMaxSh = 0;
                QuerySavedCardStarShape(rw.cardId, rwStar, rwSh, rwMaxSh);
                DrawCardWidget(rw.cardId, rw.targetShape, rwStar,
                               1448.0f + static_cast<float>(r) * 124.0f, 260.0f,
                               0.28f, -18.0f, false, false, true);
            }
        }

        // Center Showcase of Standing Floor Enemies & BOSSes (static pose frame 0)
        for (size_t e = 0; e < towerPreviewEnemies_.size() && e < 8; ++e) {
            const EnemyDef* ed = catalog_.FindEnemy(towerPreviewEnemies_[e]);
            if (!ed || !sprites_) continue;
            const bool isBoss = (catalog_.FindBoss(ed->id) != nullptr);
            const float ex = 640.0f + static_cast<float>(e % 4) * 180.0f;
            const float ey = 576.0f + static_cast<float>(e / 4) * 158.0f;
            const float sc = isBoss ? 0.68f : 1.05f;
            sprites_->DrawSprite(ed->spriteName, 0, ex, ey, sc, sc, 0.0f, ColorRGBA::White(), -16.0f);
            if (text_) {
                text_->DrawTextStyled(ed->name, ex, ey + 42.0f, 17.5,
                                      isBoss ? 0xFFFF9E8Au : 0xFFF5EFE3u, 168.0,
                                      TextStyleSpec::Button(true), -17.0f, true, true);
            }
        }
    }

    if (text_) {
        text_->DrawTextStyled(
            "欢迎来到魔塔蛋糕（共 71 节点 / 142 个普通与困难关卡）！\n"
            "开局即享海量火苗，在限时鼠潮中突破重围，赢取高阶转职卡片与丰厚金币奖励！",
            546.0f, 926.0f, 19.5, 0xFFF4ECE0u, 820.0, TextStyleSpec::Body(false), -16.0f);
    }

    // Authentic Start Climb Button at (1584, 1004) — spr_tower_cake_start_btn has baked "开始挑战" art!
    const Rect startR{1436.0f, 954.0f, 296.0f, 100.0f};
    const bool stHov = startR.Contains(lastInput_.mouseX, lastInput_.mouseY);
    if (sprites_) {
        sprites_->DrawSprite("spr_tower_cake_start_btn", stHov ? 1 : 0, 1584.0f, 1004.0f,
                             1.8f, 1.8f, 0.0f, ColorRGBA::White(), -18.0f);
    }

    if (towerConfirmOpen_) {
        DrawConfirmDialog(
            960.0f, 540.0f, "确认窗口",
            "这个关卡的难度很高，推荐先使用低难度进行\n练习。\n你确定要以最高难度开始这个关卡吗？",
            lastInput_, -350.0f);
    }
}

// ==================== Room 3: Scrollable 84-Card Ready Room ====================

void FvmGameApp::RenderReady() {
    renderer_->BeginFrame(0.0f, 0.0f, 0.0f, 1.0f);
    if (sprites_) {
        sprites_->DrawSprite("spr_ready_room_bg", 0, 960.0f, 540.0f, 1.0f, 1.0f, 0.0f,
                             ColorRGBA::White(), 90.0f);
    }

    const bool allowHov = !townPanels_.IsOpen() && !enemyPreviewModalOpen_ &&
                          !readyQuitConfirmOpen_ && !readyGuideConfirmOpen_ && !islandNoticeOpen_;

    // 1. Header: Level name on golden title plaque (498, 39); no custom back button/debug text.
    if (text_) {
        text_->DrawTextStyled(activeBattleNode_.name, 498.0f, 39.0f, 25.5, 0xFF5C4210u,
                              340.0, TextStyleSpec::InkOnLight(true), -10.0f, true, true);
    }

    // 2. Left-Upper Clean Map Thumbnail (upstream obj_readyroom_manager/Draw_0.gml:285-293 — no overlaid mice)
    if (sprites_ && !activeLevelCfg_.mapSprite.empty()) {
        sprites_->DrawSpriteStretched(activeLevelCfg_.mapSprite, 0,
                                      136.0f, 95.0f, 634.0f, 398.0f,
                                      ColorRGBA::White(), 10.0f,
                                      ShaderMode::ClipRRect, 136.0f, 95.0f, 634.0f, 398.0f, 18.0f);

        sprites_->DrawSprite("spr_ready_room_map_border", 0, 453.0f, 294.0f,
                             0.9f, 0.9f, 0.0f, ColorRGBA::White(), 2.0f);
        const bool prevHov = allowHov &&
                             SpriteBounds("spr_ready_room_preview_btn", 735.0f, 455.0f, 1.0f, 1.0f)
                                 .Contains(lastInput_.mouseX, lastInput_.mouseY);
        sprites_->DrawSprite("spr_ready_room_preview_btn", prevHov ? 1 : 0, 735.0f, 455.0f,
                             1.0f, 1.0f, 0.0f, ColorRGBA::White(), 1.0f);
    }

    DrawRoundedPanel({140.0f, 370.0f, 316.0f, 104.0f}, 0x0E1622B8u, 10.0f, 2.5f);
    if (text_) {
        char line1[64], line2[64], line3[96];
        std::snprintf(line1, sizeof(line1), "初始火苗：%d", activeLevelCfg_.startingFlame);
        if (activeLevelCfg_.timeLimitSec <= 0.0f) {
            std::snprintf(line2, sizeof(line2), "关卡限时：无");
        } else {
            std::snprintf(line2, sizeof(line2), "关卡限时：%d秒",
                          static_cast<int>(std::lround(activeLevelCfg_.timeLimitSec)));
        }
        const char* tfName = (activeLevelCfg_.timeFeature == LevelTimeFeature::Sandstorm) ? "沙漠风暴"
                           : (activeLevelCfg_.timeFeature == LevelTimeFeature::Fog)       ? "黑夜浓雾"
                           : (activeLevelCfg_.timeFeature == LevelTimeFeature::Night)     ? "黑夜"
                                                                                          : "白天";
        std::snprintf(line3, sizeof(line3), "关卡特性：%s", tfName);
        text_->DrawTextStyled(line1, 150.0f, 380.0f, 20.0, 0xFFFFE685u, 300.0, TextStyleSpec::Body(false), 1.0f);
        text_->DrawTextStyled(line2, 150.0f, 413.0f, 20.0, 0xFFEAF6FFu, 300.0, TextStyleSpec::Body(false), 1.0f);
        text_->DrawTextStyled(line3, 150.0f, 446.0f, 18.5, 0xFFF5EFE2u, 300.0, TextStyleSpec::Body(false), 1.0f);

        int bossWaves = 0;
        for (const auto& w : activeLevelCfg_.waves) {
            if (w.isBoss) ++bossWaves;
        }
        const int preWaves = std::clamp(activeLevelCfg_.eliteWave, 0, activeLevelCfg_.totalWaves);
        const int eliteWaves = std::max(0, activeLevelCfg_.totalWaves - preWaves);
        char b0[16], b1[16], b2[16];
        std::snprintf(b0, sizeof(b0), "%d", preWaves);
        std::snprintf(b1, sizeof(b1), "%d", eliteWaves);
        std::snprintf(b2, sizeof(b2), "%d", bossWaves);
        text_->DrawTextStyled(b0, 248.0f, 614.0f, 24.0, 0xFFFFF8E8u, 80.0, TextStyleSpec::HudDigit(true), -5.0f, true, true);
        text_->DrawTextStyled(b1, 486.0f, 614.0f, 24.0, 0xFFFFF8E8u, 80.0, TextStyleSpec::HudDigit(true), -5.0f, true, true);
        text_->DrawTextStyled(b2, 701.0f, 614.0f, 24.0, 0xFFFFD875u, 80.0, TextStyleSpec::HudDigit(true), -5.0f, true, true);
    }

    // 3. Bottom-Left Equipment Configuration Slots (live equipped weapons & gems)
    if (sprites_) {
        const char* wSlots[3] = {"main_weapon", "secondary_weapon", "super_weapon"};
        for (int i = 0; i < 3; ++i) {
            const float wy = 786.0f + static_cast<float>(i) * 100.0f;
            sprites_->DrawSprite("spr_package_weapon_bg", 0, 242.0f, wy, 1.30f, 1.30f, 0.0f, ColorRGBA::White(), 5.0f);
            const std::string eqW = progression_.GetEquippedWeaponInSlot(saveData_, wSlots[i]);
            if (const WeaponDef* wd = progression_.FindWeapon(eqW)) {
                sprites_->DrawSprite(wd->icon, 0, 242.0f, wy, 1.05f, 1.05f, 0.0f, ColorRGBA::White(), 3.0f);
            }
            for (int j = 0; j < 3; ++j) {
                const float gx = 362.0f + static_cast<float>(j) * 120.0f;
                sprites_->DrawSprite("spr_package_gem_bg", 0, gx, wy, 0.85f, 0.85f, 0.0f, ColorRGBA::White(), 5.0f);
                const std::string eqG = progression_.GetEquippedWeaponGemAtSlot(saveData_, wSlots[i], j);
                const GemDef* gd = progression_.FindGem(eqG);
                if (gd) {
                    sprites_->DrawSprite(gd->icon, 0, gx, wy, 0.80f, 0.80f, 0.0f, ColorRGBA::White(), 3.0f);
                    const int gemLv = progression_.GetGemLevel(saveData_, gd->id);
                    if (gemLv > 0) {
                        sprites_->DrawSprite("spr_star_slot", std::clamp(gemLv - 1, 0, 15),
                                             gx - 25.0f, wy - 26.0f, 0.75f, 0.75f, 0.0f,
                                             ColorRGBA::White(), 2.0f);
                    }
                }
            }
        }
    }

    // 4. Top-Right Selected Deck Tray: 11 visible slots per page, overlapping slot index 10.
    const int maxUnlockedSlots = std::clamp(progression_.GetMaxDeckSlots(saveData_),
                                            1, ProgressionSystem::kAbsoluteMaxDeckSlots);
    for (int vis = 0; vis < kReadyVisibleDeckCols; ++vis) {
        const int slotIdx = deckFirstVisibleSlot_ + vis;
        const float sx = kReadyDeckStartX + static_cast<float>(vis) * kReadyDeckStepX;
        if (sprites_) {
            if (slotIdx < maxUnlockedSlots && slotIdx < 21) {
                sprites_->DrawSprite("spr_ready_room_slot_number", slotIdx, sx, kReadyDeckY - 2.0f,
                                     0.9f, 0.9f, 0.0f, ColorRGBA::White(), 15.0f);
            } else {
                sprites_->DrawSprite("spr_ready_room_slot_lock", 0, sx, kReadyDeckY - 2.0f,
                                     0.9f, 0.9f, 0.0f, ColorRGBA::White(), 15.0f);
            }
        }
        if (slotIdx >= 21) continue;
        bool incomingFlight = false;
        for (const auto& fc : flyingCards_) {
            if (fc.toDeck && fc.destSlot == slotIdx) {
                incomingFlight = true;
                break;
            }
        }
        if (slotIdx < static_cast<int>(selectedDeckIds_.size()) && !incomingFlight) {
            const std::string& cid = selectedDeckIds_[static_cast<size_t>(slotIdx)];
            int star = 0, shape = 0, maxShape = 0;
            QuerySavedCardStarShape(cid, star, shape, maxShape);
            const bool hov = allowHov && Rect{sx - 38.0f, kReadyDeckY - 46.0f, 76.0f, 92.0f}
                                             .Contains(lastInput_.mouseX, lastInput_.mouseY);
            DrawCardWidget(cid, shape, star, sx, kReadyDeckY, 0.255f, 5.0f, false, false, hov);
        }
    }
    if (sprites_) {
        const Rect prevPageR = SpriteBounds("spr_ready_room_slot_btn", 1777.0f, 105.0f, 1.8f, 1.8f);
        const Rect nextPageR = SpriteBounds("spr_ready_room_slot_btn", 1777.0f, 155.0f, 1.8f, 1.8f);
        const bool prevHov = allowHov && prevPageR.Contains(lastInput_.mouseX, lastInput_.mouseY);
        const bool nextHov = allowHov && nextPageR.Contains(lastInput_.mouseX, lastInput_.mouseY);
        sprites_->DrawSprite("spr_ready_room_slot_btn", prevHov ? 1 : 0, 1777.0f, 105.0f,
                             1.8f, 1.8f, 0.0f, ColorRGBA::White(), 4.0f);
        sprites_->DrawSprite("spr_ready_room_slot_btn", nextHov ? 1 : 0, 1777.0f, 155.0f,
                             -1.8f, 1.8f, 0.0f, ColorRGBA::White(), 4.0f);
    }

    // 5. 6 Custom Deck Slots + Save & Clear Deck Buttons (no debug "已解锁 X/84" text)
    if (sprites_) {
        const char* presetSprs[6] = {
            "spr_deck_select_btn_1", "spr_deck_select_btn_2", "spr_deck_select_btn_3",
            "spr_deck_select_btn_4", "spr_deck_select_btn_5", "spr_deck_select_btn_6"
        };
        for (int p = 1; p <= 6; ++p) {
            const float px = 1055.0f + 79.0f * static_cast<float>(p);
            const bool active = (p == activePresetTab_);
            sprites_->DrawSprite(presetSprs[p - 1], active ? 1 : 0, px, 227.0f,
                                 0.45f, 0.45f, 0.0f, ColorRGBA::White(), 5.0f);
        }
        const bool saveHov = allowHov && SpriteBounds("spr_deck_save_btn", 1657.0f, 225.0f, 0.85f, 0.85f)
                                             .Contains(lastInput_.mouseX, lastInput_.mouseY);
        const bool clearHov = allowHov && SpriteBounds("spr_deck_clear_btn", 1762.0f, 225.0f, 0.85f, 0.85f)
                                              .Contains(lastInput_.mouseX, lastInput_.mouseY);
        sprites_->DrawSprite("spr_deck_save_btn", saveHov ? 1 : 0, 1657.0f, 225.0f,
                             0.85f, 0.85f, 0.0f, ColorRGBA::White(), 5.0f);
        sprites_->DrawSprite("spr_deck_clear_btn", clearHov ? 1 : 0, 1762.0f, 225.0f,
                             0.85f, 0.85f, 0.0f, ColorRGBA::White(), 5.0f);
    }

    // 6. Scrollable 86-Card Backpack Grid
    const int totalPoolRows = std::max(kReadyPoolVisibleRows,
                                       (static_cast<int>(availableCardPool_.size()) + kReadyPoolCols - 1) / kReadyPoolCols);
    const float maxPoolScroll = std::max(0.0f, static_cast<float>(totalPoolRows - kReadyPoolVisibleRows) * kReadyPoolStepY);
    const float visualReadyScrollY = prevReadyPoolScrollY_ +
        (readyPoolScrollY_ - prevReadyPoolScrollY_) * std::clamp(renderAlpha_, 0.0f, 1.0f);

    for (int r = 0; r < totalPoolRows; ++r) {
        const float gy = kReadyPoolStartY + static_cast<float>(r) * kReadyPoolStepY - visualReadyScrollY;
        if (gy < kReadyPoolClipTop || gy > kReadyPoolClipBottom) continue;

        for (int c = 0; c < kReadyPoolCols; ++c) {
            const float gx = kReadyPoolStartX + static_cast<float>(c) * kReadyPoolStepX;
            if (sprites_) {
                sprites_->DrawSprite("spr_package_slot_bg", 0, gx, gy, 0.9f, 0.9f, 0.0f,
                                     ColorRGBA::White(), 20.0f);
            }
            const size_t idx = static_cast<size_t>(r * kReadyPoolCols + c);
            if (idx < availableCardPool_.size()) {
                const std::string& cid = availableCardPool_[idx];
                int star = 0, shape = 0, maxShape = 0;
                QuerySavedCardStarShape(cid, star, shape, maxShape);

                bool inDeckOrReturning =
                    (std::find(selectedDeckIds_.begin(), selectedDeckIds_.end(), cid) != selectedDeckIds_.end());
                if (!inDeckOrReturning) {
                    for (const auto& fc : flyingCards_) {
                        if (!fc.toDeck && fc.cardId == cid) {
                            inDeckOrReturning = true;
                            break;
                        }
                    }
                }
                const bool hov = allowHov && Rect{gx - 40.0f, gy - 46.0f, 80.0f, 92.0f}
                                                 .Contains(lastInput_.mouseX, lastInput_.mouseY);
                const bool isInspected = (cid == inspectedCardId_) && !inDeckOrReturning;
                if (isInspected) {
                    DrawRoundedPanel({gx - 40.0f, gy - 48.0f, 80.0f, 96.0f}, 0xFFD95855u, 10.0f, 16.0f);
                }
                DrawCardWidget(cid, shape, star, gx, gy, 0.25f, 12.0f,
                               inDeckOrReturning, false, hov);
            }
        }
    }

    // Authentic Scrollbar Track + Thumb
    if (maxPoolScroll > 0.5f) {
        const float sbX = 1782.0f;
        const float sbTop = 310.0f;
        const float sbH = 356.0f;
        if (sprites_) {
            sprites_->DrawSprite("spr_ready_room_slider_bg", 0, sbX, sbTop + sbH * 0.5f,
                                 0.85f, 1.08f, 0.0f, ColorRGBA::White(), 8.0f);
        } else {
            DrawRoundedPanel({sbX - 7.0f, sbTop, 14.0f, sbH}, 0x1A110990u, 7.0f, 8.0f);
        }
        const float ratio = std::clamp(visualReadyScrollY / maxPoolScroll, 0.0f, 1.0f);
        const float thumbY = sbTop + 22.0f + (sbH - 44.0f) * ratio;
        if (!sprites_ || !sprites_->DrawSprite("spr_info_island_scroll_bar", 0, sbX, thumbY,
                                               1.8f, 1.8f, 0.0f, ColorRGBA::White(), 6.0f)) {
            DrawRoundedPanel({sbX - 8.0f, thumbY - 20.0f, 16.0f, 40.0f}, 0xE5B45CFFu, 8.0f, 6.0f);
        }
    }

    // Active flying cards
    const float readyAlpha = std::clamp(renderAlpha_, 0.0f, 1.0f);
    for (const auto& fc : flyingCards_) {
        const float visualAge = std::max(0.0f, static_cast<float>(fc.age) + (readyAlpha - 1.0f));
        const float t = EaseOutCubic(visualAge / static_cast<float>(std::max(1, fc.duration)));
        const float fx = fc.startX + (fc.targetX - fc.startX) * t;
        const float fy = fc.startY + (fc.targetY - fc.startY) * t - std::sin(t * 3.1415926f) * 18.0f;
        DrawCardWidget(fc.cardId, fc.shape, fc.star, fx, fy, 0.26f, -35.0f);
    }

    // 7. Bottom-Right "关卡奖励" parchment: first-clear or repeat reward summary.
    if (text_) {
        const std::string levelId = activeBattleNode_.id;
        const bool firstClear = (saveData_.clearedLevels.count(levelId) == 0);
        auto cardDisplayName = [this](const std::string& id) -> std::string {
            if (const CardDef* cd = catalog_.FindCard(id)) return cd->GetShape(0).name;
            return id;
        };
        auto weaponDisplayName = [this](const std::string& id) -> std::string {
            if (const WeaponDef* wd = progression_.FindWeapon(id)) return wd->name;
            return id;
        };
        auto gemDisplayName = [this](const std::string& id) -> std::string {
            if (const GemDef* gd = progression_.FindGem(id)) return gd->name;
            return id;
        };
        auto materialDisplayName = [this](const std::string& id) -> std::string {
            if (const MaterialDef* md = progression_.FindMaterial(id)) return md->name;
            return id;
        };
        if (!isCustomLabBattle_) {
            if (const MapNodeMeta* meta = progression_.FindMapNodeMeta(levelId)) {
                if (meta->hasParsedDropTable) {
                    const LevelDropTable& drops = firstClear ? meta->firstClearDrops : meta->repeatDrops;
                    float ty = 750.0f;
                    auto drawRewardLine = [&](const std::string& line) {
                        text_->DrawTextStyled(line, 900.0f, ty, 19.0, 0xFF6B4A1Eu, 590.0,
                                              TextStyleSpec::InkOnLight(false), -2.0f);
                        ty += 25.0f;
                    };
                    drawRewardLine("金币（" + std::to_string(drops.gold) + "）");
                    std::string itemLine;
                    for (const auto& item : drops.items) {
                        itemLine += materialDisplayName(item.first) + "（" + std::to_string(item.second) + "） ";
                    }
                    if (firstClear) {
                        drawRewardLine("技能：" + std::to_string(drops.skillLevelUnlock) + "级");
                        if (!itemLine.empty()) drawRewardLine(itemLine);
                        drawRewardLine("等级：" + std::to_string(drops.playerLevelUnlock) + "级");
                        std::string cardLine;
                        for (const auto& cid : drops.cardUnlocks) cardLine += cardDisplayName(cid) + " ";
                        if (!cardLine.empty()) drawRewardLine("卡片解锁：" + cardLine);
                        std::string weaponLine;
                        for (const auto& wid : drops.weaponUnlocks) weaponLine += weaponDisplayName(wid) + " ";
                        if (!weaponLine.empty()) drawRewardLine("武器解锁：" + weaponLine);
                        std::string gemLine;
                        for (const auto& gid : drops.gemUnlocks) gemLine += gemDisplayName(gid) + " ";
                        if (!gemLine.empty()) drawRewardLine("宝石解锁：" + gemLine);
                    } else if (!itemLine.empty()) {
                        drawRewardLine(itemLine);
                    }
                }
            }
        }
    }

    // 8. Authentic Bottom-Right Start Battle Button + Town Feature Dock
    if (sprites_) {
        const Rect startR = SpriteBounds("spr_battlestart_button", 1680.0f, 820.0f, 1.8f, 1.8f);
        const bool startHov = allowHov && startR.Contains(lastInput_.mouseX, lastInput_.mouseY) && !selectedDeckIds_.empty();
        const int btnFrame = (battleStartAnimTicks_ > 0) ? std::min(3, battleStartAnimTicks_ / 3) : 0;

        sprites_->DrawSprite("spr_battlestart_button_btm", 0, 1670.0f, 890.0f,
                             0.9f, 0.9f, 0.0f, ColorRGBA::White(), 6.0f);
        sprites_->DrawSprite("spr_battlestart_button", btnFrame, 1680.0f, 820.0f,
                             1.8f, 1.8f, 0.0f,
                             selectedDeckIds_.empty() ? ColorRGBA{0.6f, 0.6f, 0.6f, 1.0f} : ColorRGBA::White(),
                             4.0f);
        sprites_->DrawSprite("spr_battlestart_text", 0, 1680.0f, 820.0f + (btnFrame > 0 ? 4.0f : 0.0f),
                             0.9f, 0.9f, 0.0f, ColorRGBA::White(), 2.0f);
        if (startHov) {
            sprites_->DrawSprite("spr_battlestart_text", 0, 1680.0f, 820.0f,
                                 0.9f, 0.9f, 0.0f, {1.0f, 0.95f, 0.35f, 0.25f}, 1.0f,
                                 ShaderMode::HitEffect2);
        }
    }

    DrawTownBottomDock(1715.0f, 1076.0f, -15.0f, true);

    // 9. Floating card attribute tooltip on hover/click (replaces old parchment card inspector).
    if (allowHov && text_) {
        const Rect poolViewport{826.0f, kReadyPoolClipTop, 944.0f, kReadyPoolClipBottom - kReadyPoolClipTop};
        const Rect deckViewport{850.0f, 80.0f, 900.0f, 100.0f};
        if ((poolViewport.Contains(lastInput_.mouseX, lastInput_.mouseY) ||
             deckViewport.Contains(lastInput_.mouseX, lastInput_.mouseY)) &&
            !inspectedCardId_.empty()) {
            if (const CardDef* cdef = catalog_.FindCard(inspectedCardId_)) {
                int star = 0, shape = 0, maxShape = 0;
                QuerySavedCardStarShape(inspectedCardId_, star, shape, maxShape);
                const CardShapeStats& st = cdef->GetShape(shape);
                char title[128];
                std::snprintf(title, sizeof(title), "%s [★%d星 · %d转]", st.name.c_str(), star, shape);
                char stats[320];
                const float cdSec = static_cast<float>(st.cooldown[static_cast<size_t>(star)]) / 60.0f;
                std::snprintf(stats, sizeof(stats),
                              "消耗：%d 火苗  冷却：%.1f 秒\n耐久：%.0f  攻击：%.0f\n%s",
                              st.cost[static_cast<size_t>(star)], cdSec,
                              st.hp[static_cast<size_t>(star)], st.atk[static_cast<size_t>(star)],
                              st.description.empty() ? cdef->id.c_str() : st.description.c_str());
                DrawTooltipBox(lastInput_.mouseX, lastInput_.mouseY - 10.0f, title, stats, -60.0f);
            }
        }
    }

    // 10. Interactive Enemy & BOSS Lineup Modal (obj_level_preview style)
    if (enemyPreviewModalOpen_) {
        if (sprites_ && !activeLevelCfg_.mapSprite.empty()) {
            sprites_->DrawSprite(activeLevelCfg_.mapSprite, 0, 0.0f, 0.0f, 1.0f, 1.0f, 0.0f,
                                 ColorRGBA::White(), -198.0f);
        }
        DrawRoundedPanel({0.0f, 0.0f, kLogicalWidth, kLogicalHeight}, 0x000000B3u, 0.0f, -200.0f);

        const int perPage = 30;
        const int totalEnemies = static_cast<int>(levelEnemyIds_.size());
        const int pages = std::max(1, (totalEnemies + perPage - 1) / perPage);
        const int page = std::clamp(readyPreviewPage_, 0, pages - 1);
        const int startIdx = page * perPage;
        const int count = std::clamp(totalEnemies - startIdx, 0, perPage);
        const int rowsUsed = (count <= 0) ? 0 : ((count + 9) / 10);
        const float bossRowY = 300.0f + static_cast<float>(rowsUsed) * 230.0f + 40.0f;
        const float bossLabelY = bossRowY - 125.0f;

        if (text_) {
            text_->DrawTextStyled("右键点击或按ESC返回关卡", 20.0f, 20.0f, 20.0, 0xFFFFFFFFu, 420.0,
                                  TextStyleSpec::Body(false), -210.0f);
            text_->DrawTextStyled("普通敌人", 40.0f, 180.0f, 24.0, 0xFFFFFFFFu, 220.0,
                                  TextStyleSpec::Button(false), -210.0f);
            text_->DrawTextStyled("BOSS", 40.0f, bossLabelY, 24.0, 0xFFFFFFFFu, 220.0,
                                  TextStyleSpec::Button(false), -210.0f);
            if (pages > 1) {
                char pageBuf[96];
                std::snprintf(pageBuf, sizeof(pageBuf), "第 %d/%d 页　滚轮翻页", page + 1, pages);
                float tw = 0.0f, th = 0.0f;
                text_->MeasureText(pageBuf, 20.0, 420.0, TextStyleSpec::Body(false), tw, th);
                text_->DrawTextStyled(pageBuf, 1900.0f - tw, 20.0f, 20.0, 0xFFFFFFFFu, 420.0,
                                      TextStyleSpec::Body(false), -210.0f);
            }
        }

        // Compute level & difficulty HP multipliers (upstream obj_level_preview & BattleWorld::SpawnEnemy)
        const int diffTier = std::clamp(progression_.GetGameDifficulty(saveData_), 0, 3);
        const float diffMul = (diffTier <= 0) ? 0.8f : ((diffTier >= 3) ? 1.2f : 1.0f);
        float regularLevelRate = 1.0f;
        for (const auto& w : activeLevelCfg_.waves) {
            bool foundRate = false;
            for (const auto& sw : w.subwaves) {
                for (const auto& sp : sw.spawns) {
                    if (!sp.isBoss && sp.hpMultiplier > 0.01f) {
                        regularLevelRate = sp.hpMultiplier;
                        foundRate = true;
                        break;
                    }
                }
                if (foundRate) break;
            }
            if (foundRate) break;
        }
        auto queryBossLevelRate = [this](const std::string& bossId) -> float {
            for (const auto& w : activeLevelCfg_.waves) {
                if (w.bossId == bossId && w.boss1HpModify > 0.01f) return w.boss1HpModify;
                if (w.boss2Id == bossId && w.boss2HpModify > 0.01f) return w.boss2HpModify;
            }
            return 1.0f;
        };
        auto formatHpLine = [](const char* label, float baseVal, float rate) -> std::string {
            const long scaled = std::lround(static_cast<double>(baseVal) * static_cast<double>(rate));
            char buf[96];
            if (std::fabs(rate - 1.0f) > 0.001f) {
                std::snprintf(buf, sizeof(buf), "%s%ld（×%.2g）", label, scaled, static_cast<double>(rate));
            } else {
                std::snprintf(buf, sizeof(buf), "%s%ld", label, scaled);
            }
            return buf;
        };

        std::string hoverEnemyTitle;
        std::string hoverEnemyBody;
        if (sprites_) {
            for (int i = 0; i < count; ++i) {
                const std::string& eid = levelEnemyIds_[static_cast<size_t>(startIdx + i)];
                const EnemyDef* ed = catalog_.FindEnemy(eid);
                if (!ed) continue;
                const float ex = 300.0f + static_cast<float>(i % 10) * 170.0f;
                const float ey = 300.0f + static_cast<float>(i / 10) * 230.0f;
                int idleFrames = 1;
                if (const SpriteMeta* sm = sprites_->FindSprite(ed->spriteName)) {
                    if (!sm->frames.empty()) idleFrames = std::min(8, static_cast<int>(sm->frames.size()));
                }
                const int animF = static_cast<int>((appTick_ / 6u) % static_cast<uint64_t>(std::max(1, idleFrames)));
                sprites_->DrawSprite(ed->spriteName, animF, ex, ey, 0.95f, 0.95f, 0.0f,
                                     ColorRGBA::White(), -212.0f);
                if (Rect{ex - 80.0f, ey - 165.0f, 160.0f, 210.0f}.Contains(lastInput_.mouseX, lastInput_.mouseY)) {
                    hoverEnemyTitle = ed->name;
                    const float effRate = regularLevelRate * diffMul;
                    std::string desc = progression_.GetEnemyInfoDescription(ed->id);
                    if (desc.empty()) desc = ed->description;
                    hoverEnemyBody = desc;
                    if (!hoverEnemyBody.empty()) hoverEnemyBody += "\n";
                    hoverEnemyBody += formatHpLine("生命值：", ed->hp, effRate);
                    if (ed->shield > 0.0f) {
                        hoverEnemyBody += "\n" + formatHpLine("防具血量：", ed->shield, effRate);
                    }
                }
            }
            for (size_t i = 0; i < levelBossIds_.size() && i < 10; ++i) {
                const EnemyDef* ed = catalog_.FindEnemy(levelBossIds_[i]);
                if (!ed) continue;
                const BossDef* bd = catalog_.FindBoss(ed->id);
                const float bx = 300.0f + static_cast<float>(i % 5) * 340.0f;
                const float by = bossRowY + static_cast<float>(i / 5) * 280.0f;
                int idleFrames = 1;
                if (const SpriteMeta* sm = sprites_->FindSprite(ed->spriteName)) {
                    if (!sm->frames.empty()) idleFrames = std::min(8, static_cast<int>(sm->frames.size()));
                }
                const int animF = static_cast<int>((appTick_ / 6u) % static_cast<uint64_t>(std::max(1, idleFrames)));
                sprites_->DrawSprite(ed->spriteName, animF, bx, by, 1.0f, 1.0f, 0.0f,
                                     ColorRGBA::White(), -212.0f);
                if (Rect{bx - 150.0f, by - 205.0f, 300.0f, 250.0f}.Contains(lastInput_.mouseX, lastInput_.mouseY)) {
                    hoverEnemyTitle = "[BOSS] " + ed->name;
                    const float effRate = queryBossLevelRate(ed->id) * diffMul;
                    const float baseHp = bd ? bd->hp : ed->hp;
                    std::string desc = progression_.GetEnemyInfoDescription(ed->id);
                    if (desc.empty()) desc = ed->description;
                    hoverEnemyBody = desc;
                    if (!hoverEnemyBody.empty()) hoverEnemyBody += "\n";
                    hoverEnemyBody += formatHpLine("生命值：", baseHp, effRate);
                    if (ed->shield > 0.0f) {
                        hoverEnemyBody += "\n" + formatHpLine("防具血量：", ed->shield, effRate);
                    }
                }
            }
            const bool closeHov = SpriteBounds("spr_closemenu_btn", 1830.0f, 64.0f, 1.4f, 1.4f)
                                      .Contains(lastInput_.mouseX, lastInput_.mouseY);
            sprites_->DrawSprite("spr_closemenu_btn", closeHov ? 1 : 0, 1830.0f, 64.0f,
                                 1.4f, 1.4f, 0.0f, ColorRGBA::White(), -214.0f);
        }
        if (!hoverEnemyTitle.empty() && text_) {
            DrawTooltipBox(lastInput_.mouseX, lastInput_.mouseY - 12.0f,
                           hoverEnemyTitle, hoverEnemyBody, -220.0f);
        }
    }

    if (readyGuideConfirmOpen_) {
        DrawConfirmDialog(960.0f, 540.0f, "携带提示", readyGuideConfirmBody_,
                          lastInput_, -305.0f);
    }

    if (readyQuitConfirmOpen_) {
        DrawConfirmDialog(960.0f, 540.0f, "退出确认", "确定要退出吗？\n你的进度不会被保存。",
                          lastInput_, -300.0f);
    }
}

// ==================== Room 4: Real-Time Battle & MapHazardSystem HUD ====================

void FvmGameApp::RenderBattle() {
    renderer_->BeginFrame(0.08f, 0.12f, 0.10f, 1.0f);
    const float renderAlpha = (battle_.IsPaused() || battle_.GetOutcome() != BattleOutcome::InProgress ||
                               awaitingInitialPlayerPlacement_)
                                  ? 1.0f
                                  : std::clamp(renderAlpha_, 0.0f, 1.0f);
    const bool screenShakeEnabled = progression_.GetConfigFlag(saveData_, "cfg_screen_shake", true);
    const bool screenFlashEnabled = progression_.GetConfigFlag(saveData_, "cfg_screen_flash", true);
    const bool showCardHpBar = progression_.GetConfigFlag(saveData_, "cfg_card_hp_bar", false);
    const bool showEnemyHpBar = progression_.GetConfigFlag(saveData_, "cfg_enemy_hp_bar", false);
    const bool pauseDim = progression_.GetConfigFlag(saveData_, "cfg_pause_dim", pauseDimEnabled_);
    float camShakeX = 0.0f;
    float camShakeY = 0.0f;
    if (screenShakeEnabled && battleShakeTicks_ > 0) {
        const float amp = 10.0f * (static_cast<float>(battleShakeTicks_) / 12.0f);
        camShakeX = std::sin(static_cast<float>(battleShakeTicks_) * 2.3f) * amp;
        camShakeY = std::cos(static_cast<float>(battleShakeTicks_) * 3.1f) * amp * 0.75f;
    }
    auto interpPoint = [renderAlpha](float prevX, float prevY, float curX, float curY,
                                     float& outX, float& outY) {
        const float dx = curX - prevX;
        const float dy = curY - prevY;
        if ((dx * dx + dy * dy) > (160.0f * 160.0f)) {
            outX = curX;
            outY = curY;
            return;
        }
        outX = FvmGameApp::LerpSnapAxis(prevX, curX, renderAlpha);
        outY = FvmGameApp::LerpSnapAxis(prevY, curY, renderAlpha);
    };

    // 1. Authentic 1:1 unstretched level background map
    if (sprites_ && !activeLevelCfg_.mapSprite.empty()) {
        sprites_->DrawSprite(activeLevelCfg_.mapSprite, 0, camShakeX, camShakeY, 1.0f, 1.0f, 0.0f,
                             ColorRGBA::White(), 500.0f);
    }

    // 1b. Level time-limit countdown (objects/obj_battle_timer_display/Draw_0.gml:1-18:
    // MM:SS @1.8x y=200 + two centisecond digits @(960+150, 208) & @(960+180, 208) @1.0x when <= 30s)
    const int remainingFrames = battle_.GetRemainingTimeFrames();
    if (remainingFrames >= 0 && sprites_) {
        const int totalSecs = remainingFrames / 60;
        const int mins = totalSecs / 60;
        const int secs = totalSecs % 60;
        const bool urgent = (mins <= 0 && secs <= 30);
        const std::string timerSpr = urgent ? "spr_timer_number_urgent" : "spr_timer_number";
        const float tcx = kLogicalWidth * 0.5f;
        const float tcy = 200.0f;
        if (urgent) {
            const int cs = ((remainingFrames % 60) * 100) / 60;
            sprites_->DrawSprite(timerSpr, (cs / 10) % 10, tcx + 150.0f, 208.0f, 1.0f, 1.0f, 0.0f,
                                 ColorRGBA::White(), -216.0f);
            sprites_->DrawSprite(timerSpr, cs % 10, tcx + 180.0f, 208.0f, 1.0f, 1.0f, 0.0f,
                                 ColorRGBA::White(), -216.0f);
        }
        sprites_->DrawSprite(timerSpr, (mins / 10) % 10, tcx - 100.0f, tcy, 1.8f, 1.8f, 0.0f,
                             ColorRGBA::White(), -216.0f);
        sprites_->DrawSprite(timerSpr, mins % 10, tcx - 50.0f, tcy, 1.8f, 1.8f, 0.0f,
                             ColorRGBA::White(), -216.0f);
        sprites_->DrawSprite("spr_timer_split", urgent ? 1 : 0, tcx, tcy, 1.8f, 1.8f, 0.0f,
                             ColorRGBA::White(), -216.0f);
        sprites_->DrawSprite(timerSpr, secs / 10, tcx + 50.0f, tcy, 1.8f, 1.8f, 0.0f,
                             ColorRGBA::White(), -216.0f);
        sprites_->DrawSprite(timerSpr, secs % 10, tcx + 100.0f, tcy, 1.8f, 1.8f, 0.0f,
                             ColorRGBA::White(), -216.0f);
    }

    // 2. Dynamic Row Guards from BattleWorld
    if (sprites_) {
        for (const RowGuard& g : battle_.GetRowGuards()) {
            if (!g.alive) continue;
            int totalFrames = 22;
            if (const SpriteMeta* sm = sprites_->FindSprite(g.spriteName)) {
                if (!sm->frames.empty()) {
                    totalFrames = static_cast<int>(sm->frames.size());
                }
            }
            const int frame = SpriteAnimSystem::ComputeRowGuardFrame(
                g.spriteName, g.isCrab, static_cast<int>(g.state), g.timer, totalFrames);
            const float guardScaleX = 1.75f * (g.dirX < 0.0f ? -1.0f : 1.0f);
            float gx = g.x;
            float gy = g.y;
            auto git = prevGuardPos_.find(g.row);
            if (git != prevGuardPos_.end()) {
                interpPoint(git->second.first, git->second.second, g.x, g.y, gx, gy);
            }
            sprites_->DrawSprite(g.spriteName, frame, gx + camShakeX, gy + 26.0f + camShakeY, guardScaleX, 1.75f, 0.0f,
                                 ColorRGBA::White(), 205.0f - static_cast<float>(g.row) * 20.0f);
        }
    }

    // 3. Chapter Environmental Hazards & Weather
    mapHazards_.Render(renderer_, sprites_, appTick_, renderAlpha);

    // 4. Pure placement ghost preview (obj_card_preview style; hidden when quick_placement is enabled)
    const bool quickPlaceEnabled = progression_.GetConfigFlag(saveData_, "cfg_quick_place", false);
    const GridCoord hoverGc = battle_.WorldToGrid(lastInput_.mouseX, lastInput_.mouseY + 35.0f);
    EntityId shovelHighlightCardId = kInvalidEntityId;
    const auto& slots = battle_.GetSlots();
    const std::string prevPlacedCardId = SpriteAnimSystem::GetBattlePrevPlacedCardId(battle_);
    int prevPlacedCardShape = 0;
    if (!prevPlacedCardId.empty()) {
        int pStar = 0, pMaxSh = 0;
        QuerySavedCardStarShape(prevPlacedCardId, pStar, prevPlacedCardShape, pMaxSh);
    }
    if (hoverGc.valid && holdingShovel_) {
        if (const GridCell* cell = battle_.GetCell(hoverGc.col, hoverGc.row)) {
            for (CardLayer layer : kShovelLayerOrder) {
                const EntityId id = cell->cardLayers[static_cast<int>(layer)];
                if (id == kInvalidEntityId) continue;
                const CardBase* c = battle_.FindCard(id);
                if (c != nullptr && c->alive && c->canShovelRemove && c->cardId != "player") {
                    shovelHighlightCardId = id;
                    break;
                }
            }
        }
        if (shovelHighlightCardId == kInvalidEntityId) {
            for (CardLayer layer : kShovelLayerOrder) {
                for (const auto& up : battle_.GetCards()) {
                    const CardBase* c = up.get();
                    if (c != nullptr && c->alive && c->canShovelRemove && c->cardId != "player" &&
                        c->layer == layer && c->gridCol == hoverGc.col && c->gridRow == hoverGc.row) {
                        shovelHighlightCardId = c->id;
                        break;
                    }
                }
                if (shovelHighlightCardId != kInvalidEntityId) break;
            }
        }
    } else if (!quickPlaceEnabled && hoverGc.valid && heldSlotIdx_ >= 0 &&
               heldSlotIdx_ < static_cast<int>(slots.size())) {
        const auto& heldSlot = slots[static_cast<size_t>(heldSlotIdx_)];
        const bool valid = battle_.CanPlaceCard(heldSlot.cardId, hoverGc.col, hoverGc.row, heldSlot.shape);
        if (valid && sprites_) {
            const WorldPos wp = battle_.GridToWorld(hoverGc.col, hoverGc.row);
            const std::string ghostSpr = (heldSlot.cardId == "magic_chicken" && !prevPlacedCardId.empty())
                ? CardSpriteName(prevPlacedCardId, prevPlacedCardShape)
                : CardSpriteName(heldSlot.cardId, heldSlot.shape);
            sprites_->DrawSprite(ghostSpr, 0,
                                 wp.x + camShakeX, wp.y + 22.0f + camShakeY,
                                 1.8f, 1.8f, 0.0f, ColorRGBA{1.0f, 1.0f, 1.0f, 0.5f}, 255.0f);
        }
    }

    // 5. Render planted cards (water ripples, per-card state-machine animIndex, star badges, parsnip wind shield, ladders, HP bars)
    const int waterRippleFrame = static_cast<int>((battle_.GetBattleTick() / 5u) % 4u);
    std::vector<std::pair<int, int>> parsnipCenters;
    for (const auto& up : battle_.GetCards()) {
        const CardBase* c = up.get();
        if (c != nullptr && c->alive && c->cardId == "parsnip_salad") {
            parsnipCenters.emplace_back(c->gridCol, c->gridRow);
        }
    }
    int parsnipShieldFrameCount = 1;
    if (!parsnipCenters.empty() && sprites_) {
        if (const SpriteMeta* sm = sprites_->FindSprite("spr_parsnip_salad_effect")) {
            if (!sm->frames.empty()) parsnipShieldFrameCount = static_cast<int>(sm->frames.size());
        }
    }
    const int parsnipShieldFrame = static_cast<int>(
        (battle_.GetBattleTick() / 5u) % static_cast<uint64_t>(std::max(1, parsnipShieldFrameCount)));
    float interpPlayerWorldX = -99999.0f;
    float interpPlayerWorldY = -99999.0f;
    for (const auto& up : battle_.GetCards()) {
        const CardBase* c = up.get();
        if (!c || !c->alive) continue;
        const bool isPlayerCard = (c->cardId == "player");
        const float layerOffset = (c->layer == CardLayer::Base) ? 12.0f
                                : (c->layer == CardLayer::Overlay) ? -6.0f : 0.0f;
        const float depth = 200.0f - static_cast<float>(c->gridRow) * 20.0f + layerOffset;
        int animFrame = std::max(0, static_cast<int>(c->animIndex));

        ColorRGBA tint = c->isSlowdown ? ColorRGBA{0.65f, 0.85f, 1.0f, 1.0f} : ColorRGBA::White();
        if (c->id == shovelHighlightCardId) {
            tint = ColorRGBA{1.0f, 0.52f, 0.48f, 1.0f};
        }

        ShaderMode sh = ShaderMode::Normal;
        float p0 = 0.0f, p1 = 0.0f, p2 = 0.0f, p3 = 0.0f;
        if (screenFlashEnabled && c->flashValue > 0.0f) {
            sh = ShaderMode::HitEffect;
            p0 = 1.0f - std::clamp(c->flashValue / 200.0f, 0.0f, 1.0f);
            p1 = p2 = p3 = 0.85f;
        }
        const float footOffset = (c->layer == CardLayer::Base) ? 10.0f : 22.0f;
        const float cardAlpha = std::clamp(c->drawAlpha, 0.0f, 1.0f);
        tint.a = std::clamp(tint.a * cardAlpha, 0.0f, 1.0f);
        std::string spr;
        if (const OwnedCardSave* oc = progression_.FindOwnedCard(saveData_, c->cardId)) {
            if (oc->attireId > 0) {
                const std::string attireSpr =
                    progression_.GetCardEquippedAttireSprite(saveData_, c->cardId, c->shape);
                if (!attireSpr.empty() && (!sprites_ || sprites_->FindSprite(attireSpr) != nullptr)) {
                    spr = attireSpr;
                }
            }
        }
        if (spr.empty()) spr = c->spriteName;
        if (spr.empty() || (sprites_ && sprites_->FindSprite(spr) == nullptr)) {
            spr = CardSpriteName(c->cardId, c->shape);
        }
        float cardWorldX = c->x;
        float cardWorldY = c->y;
        auto cit = prevCardPos_.find(c->id);
        if (cit != prevCardPos_.end()) {
            interpPoint(cit->second.first, cit->second.second, c->x, c->y, cardWorldX, cardWorldY);
        }
        const float drawX = cardWorldX + camShakeX;
        const float drawY = cardWorldY + footOffset + camShakeY;
        if (isPlayerCard) {
            interpPlayerWorldX = cardWorldX;
            interpPlayerWorldY = cardWorldY + footOffset;
        }

        // 5a. Upstream obj_in_water_effect (spr_in_water_2) on lilypad / direct-water plants
        if (sprites_ && c->cardId != "player") {
            const GridCell* cCell = battle_.GetCell(c->gridCol, c->gridRow);
            if (cCell && cCell->terrain == TerrainType::Water) {
                const CardDef* cDef = battle_.FindCardDef(c->cardId);
                if (!cDef) cDef = catalog_.FindCard(c->cardId);
                const bool isLilypad = (c->layer == CardLayer::Base) ||
                    (cDef && cDef->GetShape(c->shape).plantType == "lilypad");
                const bool isAquaticPlant = (c->layer == CardLayer::Main) &&
                    (c->shapeFeature == "water" ||
                     (cDef && (cDef->featureType == "water" ||
                               cDef->GetShape(c->shape).featureType == "water")));
                if (isLilypad || isAquaticPlant) {
                    sprites_->DrawSprite("spr_in_water_2", waterRippleFrame, drawX, drawY,
                                         1.8f, 1.8f, 0.0f,
                                         ColorRGBA{1.0f, 1.0f, 1.0f, cardAlpha}, depth + 5.0f);
                }
            }
        }

        // Upstream obj_player_character/Create_0.gml:22 uses image_xscale = image_yscale = 1.6 (regular cards use 1.8).
        const float cardScale = isPlayerCard ? 1.6f : 1.8f;
        bool drew = false;
        if (sprites_) {
            if (c->isMedusaStatue) {
                int statueFrames = 12;
                if (const SpriteMeta* sm = sprites_->FindSprite("spr_medusa_statue")) {
                    if (!sm->frames.empty()) statueFrames = static_cast<int>(sm->frames.size());
                }
                const int statueF = static_cast<int>((battle_.GetBattleTick() / 5u) %
                                                     static_cast<uint64_t>(std::max(1, statueFrames)));
                drew = sprites_->DrawSprite("spr_medusa_statue", statueF, drawX, drawY, cardScale, cardScale, 0.0f,
                                            tint, depth, sh, p0, p1, p2, p3);
            } else {
                if (const SpriteMeta* sm = sprites_->FindSprite(spr)) {
                    if (!sm->frames.empty()) {
                        animFrame = std::clamp(animFrame, 0, static_cast<int>(sm->frames.size()) - 1);
                    }
                }
                drew = sprites_->DrawSprite(spr, animFrame, drawX, drawY, cardScale, cardScale, 0.0f,
                                            tint, depth, sh, p0, p1, p2, p3);
            }
        }
        if (!drew) {
            SpriteDrawCmd fb{};
            fb.x = c->x + camShakeX; fb.y = c->y + camShakeY; fb.w = 72.0f; fb.h = 72.0f;
            fb.originX = 0.5f; fb.originY = 0.5f;
            fb.color = ColorRGBA::FromU32(0xF5B041FFu);
            fb.color.a = cardAlpha;
            fb.depth = depth;
            renderer_->Submit(fb);
        }

        // 5b. Upstream banding_star_obj (obj_stars: spr_star_4..16 + spr_star_slot for 1..3 stars)
        if (c->star >= 1 && c->cardId != "player" && sprites_) {
            const int clampedStar = std::clamp(c->star, 1, 16);
            bool drewStar = false;
            if (clampedStar >= 4) {
                const std::string starSpr = "spr_star_" + std::to_string(clampedStar);
                if (const SpriteMeta* sm = sprites_->FindSprite(starSpr)) {
                    const int fCount = std::max(1, static_cast<int>(sm->frames.size()));
                    const int starFrame = (fCount > 1)
                        ? static_cast<int>((battle_.GetBattleTick() / 6u) % static_cast<uint64_t>(fCount))
                        : 0;
                    drewStar = sprites_->DrawSprite(starSpr, starFrame, drawX, drawY - 5.0f,
                                                    1.6f, 1.6f, 0.0f,
                                                    ColorRGBA{1.0f, 1.0f, 1.0f, cardAlpha}, depth - 1.0f);
                }
            }
            if (!drewStar) {
                // spr_star_slot has origin (18, 18); offset (+10, +5) centers badge at (drawX, drawY - 5)
                sprites_->DrawSprite("spr_star_slot", clampedStar - 1, drawX + 10.0f, drawY + 5.0f,
                                     1.1f, 1.1f, 0.0f,
                                     ColorRGBA{1.0f, 1.0f, 1.0f, cardAlpha}, depth - 1.0f);
            }
        }

        if (c->isFrozen && !c->isMedusaStatue && sprites_) {
            sprites_->DrawSprite("spr_mouse_frozen", 0, drawX, drawY + 95.0f, 1.8f, 1.8f, 0.0f,
                                 ColorRGBA{1.0f, 1.0f, 1.0f, cardAlpha}, depth - 1.1f);
        }
        if (c->state == CardState::Sleep && !c->isMedusaStatue &&
            !SpriteAnimSystem::HasBuiltInWakeAnim(*c) && sprites_) {
            const int sleepFrame = static_cast<int>((battle_.GetBattleTick() / 8u) % 6u);
            sprites_->DrawSprite("spr_card_sleep", sleepFrame, drawX - 15.0f, drawY - 20.0f,
                                 1.8f, 1.8f, 0.0f,
                                 ColorRGBA{1.0f, 1.0f, 1.0f, cardAlpha}, depth - 1.2f);
        }

        // Upstream obj_card_parent/Draw_0.gml:29-34: persistent 5x5 parsnip_salad wind shield (including self)
        if (!parsnipCenters.empty() && !isPlayerCard && c->layer != CardLayer::Floating && sprites_) {
            bool inParsnip5x5 = false;
            for (const auto& pc : parsnipCenters) {
                if (std::abs(c->gridCol - pc.first) <= 2 && std::abs(c->gridRow - pc.second) <= 2) {
                    inParsnip5x5 = true;
                    break;
                }
            }
            if (inParsnip5x5) {
                sprites_->DrawSprite("spr_parsnip_salad_effect", parsnipShieldFrame,
                                     drawX, drawY - 95.0f, 1.8f, 1.8f, 0.0f,
                                     ColorRGBA{1.0f, 1.0f, 1.0f, cardAlpha}, depth - 1.4f);
            }
        }

        // 5c. Card HP bar independently controlled by cfg_card_hp_bar (with cfg_hp_bar_mode fallback)
        if (showCardHpBar && c->hp > 0.0f && c->hp < c->maxHp && c->layer != CardLayer::Floating) {
            const float bw = 58.0f;
            const float ratio = std::clamp(c->hp / std::max(1.0f, c->maxHp), 0.0f, 1.0f);
            const float barY = (c->layer == CardLayer::Base) ? (c->y + 10.0f + camShakeY)
                             : (c->layer == CardLayer::Overlay) ? (c->y - 54.0f + camShakeY)
                                                                : (c->y - 44.0f + camShakeY);
            const uint32_t barCol = (c->layer == CardLayer::Base) ? 0xFFE04CFFu
                                  : (c->layer == CardLayer::Overlay) ? 0x7CFC4CFFu
                                                                     : 0x5CE65CFFu;
            DrawRoundedPanel({c->x + camShakeX - bw * 0.5f, barY, bw, 7.0f}, 0x000000B0u, 3.0f, depth - 2.0f);
            DrawRoundedPanel({c->x + camShakeX - bw * 0.5f + 1.0f, barY + 1.0f, (bw - 2.0f) * ratio, 5.0f},
                             barCol, 2.5f, depth - 3.0f);
        }
    }

    // 5d. Upstream obj_ladder (spr_ladder) rendered on cells with cell->hasLadder
    for (int r = 0; r < battle_.GetRows(); ++r) {
        for (int col = 0; col < battle_.GetCols(); ++col) {
            const GridCell* cell = battle_.GetCell(col, r);
            if (!cell || !cell->hasLadder) continue;
            const CardBase* hostCard = nullptr;
            const CardLayer prioLayers[3] = {CardLayer::Overlay, CardLayer::Main, CardLayer::Base};
            for (CardLayer l : prioLayers) {
                const EntityId cid = cell->cardLayers[static_cast<int>(l)];
                if (cid == kInvalidEntityId) continue;
                const CardBase* cand = battle_.FindCard(cid);
                if (cand && cand->alive && cand->cardId != "player") {
                    hostCard = cand;
                    break;
                }
            }
            if (!hostCard) {
                for (const auto& up : battle_.GetCards()) {
                    const CardBase* cand = up.get();
                    if (cand && cand->alive && cand->cardId != "player" &&
                        cand->layer != CardLayer::Floating &&
                        cand->gridCol == col && cand->gridRow == r) {
                        hostCard = cand;
                        break;
                    }
                }
            }
            if (!hostCard) continue;
            const float hostFootOffset = (hostCard->layer == CardLayer::Base) ? 10.0f : 22.0f;
            const float lx = hostCard->x + 20.0f + camShakeX;
            const float ly = hostCard->y + hostFootOffset + 10.0f + camShakeY;
            const float lAlpha = std::clamp(hostCard->drawAlpha, 0.0f, 1.0f);
            const float lDepth = 200.0f - static_cast<float>(r) * 20.0f - 7.5f;
            if (!sprites_ || !sprites_->DrawSprite("spr_ladder", 0, lx, ly, 1.8f, 1.8f, 0.0f,
                                                   ColorRGBA{1.0f, 1.0f, 1.0f, lAlpha}, lDepth)) {
                DrawRoundedPanel({lx - 18.0f, ly - 90.0f, 36.0f, 90.0f}, 0xB88644E0u, 4.0f, lDepth);
            }
        }
    }

    // 6. Render enemies & BOSSes (+ water ripples, frozen/scared/stun overlays, HP bars)
    int stunFrameCount = 7;
    if (sprites_) {
        if (const SpriteMeta* sm = sprites_->FindSprite("spr_mouse_stun")) {
            if (!sm->frames.empty()) stunFrameCount = static_cast<int>(sm->frames.size());
        }
    }
    auto isSubBossEntityId = [](const std::string& eid) -> bool {
        return eid == "mouse_train_1_body" || eid == "mouse_train_2_body" ||
               eid == "mouse_train_3_body" || eid == "thor_body" || eid == "iron_man";
    };
    auto bossAlreadyStoresGmlYOffset = [](const std::string& eid) -> bool {
        // Worlds 1-3 BOSSes & train carriages store upstream GML y = GridToWorld.y + 30..33 directly in e->y,
        // whereas regular enemies and World 4 BOSSes store e->y = GridToWorld.y (+34 added at draw time).
        return eid == "mario_mouse" || eid == "arno" || eid == "temple_pharaoh" ||
               eid == "olaf_mouse" || eid == "ice_giant_mouse" || eid == "elsa_mouse" ||
               eid == "ice_residue" || eid == "rumble" || eid == "abyss_pharaoh" ||
               eid == "pink_paul" || eid == "blonde_mary" || eid == "pete" ||
               eid == "hells_messenger" || eid == "needle_baron" || eid == "fog_julie" ||
               eid == "lieutenant_buzz" || eid == "irritable_jack" || eid == "hot_vajra" ||
               eid == "huang_xiaoming" || eid == "angelababy" ||
               eid == "mouse_train_1" || eid == "mouse_train_1_body" ||
               eid == "captain_america_mouse" || eid == "iron_man_mouse" || eid == "iron_man" ||
               eid == "mouse_train_2" || eid == "mouse_train_2_body";
    };
    std::vector<const EnemyBase*> activeBosses;
    const EnemyBase* fallbackBoss = nullptr;
    for (const auto& up : battle_.GetEnemies()) {
        const EnemyBase* e = up.get();
        if (!e || !e->alive) continue;
        if (e->isBoss && e->hp > 0.0f && !isSubBossEntityId(e->enemyId)) {
            if (catalog_.FindBoss(e->enemyId) != nullptr) {
                activeBosses.push_back(e);
            } else if (!fallbackBoss) {
                fallbackBoss = e;
            }
        }

        const float depth = 195.0f - static_cast<float>(e->gridRow) * 20.0f - (e->isBoss ? 5.0f : 0.0f);
        int animFrame = std::max(0, static_cast<int>(e->animIndex));
        if (sprites_ && !e->spriteName.empty()) {
            if (const SpriteMeta* sm = sprites_->FindSprite(e->spriteName)) {
                if (!sm->frames.empty()) {
                    animFrame = std::clamp(animFrame, 0, static_cast<int>(sm->frames.size()) - 1);
                }
            }
        }
        ColorRGBA tint = e->isFrozen ? ColorRGBA{0.45f, 0.80f, 1.0f, 1.0f}
                       : e->isSlowdown ? ColorRGBA{0.68f, 0.88f, 1.0f, 1.0f}
                                       : ColorRGBA::White();
        ShaderMode sh = ShaderMode::Normal;
        float p0 = 0.0f, p1 = 0.0f, p2 = 0.0f, p3 = 0.0f;
        if (screenFlashEnabled && e->flashValue > 0.0f) {
            sh = ShaderMode::HitEffect;
            p0 = 1.0f - std::clamp(e->flashValue / 200.0f, 0.0f, 1.0f);
            p1 = p2 = p3 = 0.9f;
        }

        const float enemyAlpha = std::clamp(e->drawAlpha, 0.0f, 1.0f);
        tint.a = std::clamp(tint.a * enemyAlpha, 0.0f, 1.0f);
        // Upstream obj_enemy_parent/Create_0.gml:1-2 & all 48 BOSSes use image_xscale = image_yscale = 1.8.
        const float scaleY = 1.8f;
        const float signedScale = (e->drawScaleX < 0.0f) ? std::min(-0.01f, e->drawScaleX)
                                                         : std::max(0.01f, e->drawScaleX);
        const float scaleX = scaleY * signedScale;
        float enemyDrawX = e->x;
        float enemyDrawY = e->y;
        auto eit = prevEnemyPos_.find(e->id);
        if (eit != prevEnemyPos_.end()) {
            interpPoint(eit->second.first, eit->second.second, e->x, e->y, enemyDrawX, enemyDrawY);
        }
        const float drawEx = enemyDrawX + camShakeX;
        const float enemyFootOffset = bossAlreadyStoresGmlYOffset(e->enemyId) ? 0.0f : 34.0f;
        const float enemyBaseY = enemyDrawY + enemyFootOffset + camShakeY;
        bool drew = sprites_ && !e->spriteName.empty() &&
                    sprites_->DrawSprite(e->spriteName, animFrame, drawEx, enemyBaseY,
                                         scaleX, scaleY, 0.0f, tint, depth, sh, p0, p1, p2, p3);
        if (!drew) {
            SpriteDrawCmd fb{};
            fb.x = drawEx; fb.y = enemyDrawY + camShakeY;
            fb.w = (e->isBoss ? 130.0f : 74.0f) * std::fabs(signedScale);
            fb.h = e->isBoss ? 150.0f : 88.0f;
            fb.originX = 0.5f; fb.originY = 0.5f;
            fb.color = e->isBoss ? ColorRGBA::FromU32(0xC0392BFFu) : ColorRGBA::FromU32(0x8E8E93FFu);
            fb.color.a = enemyAlpha;
            fb.depth = depth;
            renderer_->Submit(fb);
        }

        // Upstream water enemy surface ripple (spr_in_water_2)
        if (sprites_ && !e->isBoss && e->feature == TargetFeature::Water) {
            const GridCoord egc = battle_.WorldToGrid(e->x, e->y);
            const GridCell* eCell = egc.valid ? battle_.GetCell(egc.col, egc.row) : nullptr;
            if (eCell && eCell->terrain == TerrainType::Water) {
                sprites_->DrawSprite("spr_in_water_2", waterRippleFrame,
                                     drawEx - 15.0f, enemyBaseY - 38.0f,
                                     1.8f, 1.8f, 0.0f,
                                     ColorRGBA{1.0f, 1.0f, 1.0f, enemyAlpha}, depth - 0.5f);
            }
        }

        // Upstream obj_enemy_parent/Draw_0.gml status overlays: frozen, scared, stunned
        if (e->isFrozen && sprites_) {
            sprites_->DrawSprite("spr_mouse_frozen", 0, drawEx, enemyBaseY + 50.0f,
                                 1.8f, 1.8f, 0.0f,
                                 ColorRGBA{1.0f, 1.0f, 1.0f, enemyAlpha}, depth - 1.0f);
        }
        if (e->isScare && sprites_) {
            sprites_->DrawSprite("spr_mouse_scared", 0, drawEx - 45.0f, enemyBaseY - 125.0f,
                                 1.8f, 1.8f, 0.0f,
                                 ColorRGBA{1.0f, 1.0f, 1.0f, enemyAlpha}, depth - 1.2f);
        }
        if ((e->isStun || e->stunTimer > 0) && sprites_) {
            const int nStun = std::max(1, stunFrameCount);
            const int stunFrame = (nStun - ((std::max(0, e->stunTimer) / 5) % nStun)) % nStun;
            sprites_->DrawSprite("spr_mouse_stun", stunFrame, drawEx - 20.0f, enemyBaseY - 150.0f,
                                 1.8f, 1.8f, 0.0f,
                                 ColorRGBA{1.0f, 1.0f, 1.0f, enemyAlpha}, depth - 1.3f);
        }

        // Enemy HP bar independently controlled by cfg_enemy_hp_bar (with cfg_hp_bar_mode fallback)
        if (showEnemyHpBar && !e->isBoss && e->hp > 0.0f && (e->hp < e->maxHp || e->shieldHp > 0.0f)) {
            const float bw = 62.0f;
            const float bx = drawEx - bw * 0.5f;
            const float by = enemyDrawY + camShakeY - 54.0f;
            DrawRoundedPanel({bx, by, bw, 8.0f}, 0x0E0E0ECCu, 4.0f, depth - 2.0f);
            const float ratio = std::clamp(e->hp / std::max(1.0f, e->maxHp), 0.0f, 1.0f);
            DrawRoundedPanel({bx + 1.0f, by + 1.0f, (bw - 2.0f) * ratio, 6.0f},
                             e->shieldHp > 0.0f ? 0x4FC3FFFFu : 0xF04438FFu, 3.0f, depth - 3.0f);
        }
    }

    // 6b. Render dying enemy fall-over animations + spinning parabolic armor drops (obj_enemy_armor)
    if (sprites_) {
        for (const auto& d : dyingEnemies_) {
            if (d.spriteName.empty() || d.alpha <= 0.01f) continue;
            const int step = std::min(d.frameCount - 1, d.ageTicks / std::max(1, d.flashSpeed));
            int frame = std::max(0, d.startFrame + std::max(0, step));
            if (const SpriteMeta* sm = sprites_->FindSprite(d.spriteName)) {
                if (!sm->frames.empty()) {
                    frame = std::clamp(frame, 0, static_cast<int>(sm->frames.size()) - 1);
                }
            }
            const float depth = 196.0f - static_cast<float>(d.gridRow) * 20.0f;
            sprites_->DrawSprite(d.spriteName, frame, d.x + camShakeX, d.y + 34.0f + camShakeY,
                                 d.scaleX, d.scaleY, 0.0f,
                                 ColorRGBA{1.0f, 1.0f, 1.0f, std::clamp(d.alpha, 0.0f, 1.0f)},
                                 depth);
        }
        for (const auto& ad : armorDrops_) {
            if (ad.spriteName.empty() || ad.alpha <= 0.01f) continue;
            int frame = std::max(0, ad.frame);
            if (const SpriteMeta* sm = sprites_->FindSprite(ad.spriteName)) {
                if (!sm->frames.empty()) {
                    frame = std::clamp(frame, 0, static_cast<int>(sm->frames.size()) - 1);
                }
            }
            const float rotRad = -ad.angleDeg * (3.1415926535f / 180.0f);
            const float depth = 194.5f - static_cast<float>(ad.gridRow) * 20.0f;
            sprites_->DrawSprite(ad.spriteName, frame, ad.x + camShakeX, ad.y + camShakeY,
                                 ad.scale, ad.scale, rotRad,
                                 ColorRGBA{1.0f, 1.0f, 1.0f, std::clamp(ad.alpha, 0.0f, 1.0f)},
                                 depth);
        }
    }

    // 7. Render bullets (driven by per-bullet animIndex & SpriteAnimSystem::GetBulletVisualTransform)
    for (const auto& up : battle_.GetBullets()) {
        const BulletBase* b = up.get();
        if (!b || !b->alive) continue;
        const float depth = 185.0f - static_cast<float>(b->row) * 20.0f;
        int animFrame = std::max(0, static_cast<int>(b->animIndex));
        if (sprites_ && !b->spriteName.empty()) {
            if (const SpriteMeta* sm = sprites_->FindSprite(b->spriteName)) {
                if (!sm->frames.empty()) {
                    animFrame = std::clamp(animFrame, 0, static_cast<int>(sm->frames.size()) - 1);
                }
            }
        }
        float bulletDrawX = b->x;
        float bulletDrawY = b->y;
        auto bit = prevBulletPos_.find(b->id);
        if (bit != prevBulletPos_.end()) {
            interpPoint(bit->second.first, bit->second.second, b->x, b->y,
                        bulletDrawX, bulletDrawY);
        }
        bulletDrawX += camShakeX;
        bulletDrawY += camShakeY;
        const BulletVisualTransform bxf = SpriteAnimSystem::GetBulletVisualTransform(b->id);
        bool drew = sprites_ && !b->spriteName.empty() &&
                    sprites_->DrawSprite(b->spriteName, animFrame, bulletDrawX, bulletDrawY,
                                         1.8f * bxf.scaleX, 1.8f * bxf.scaleY, bxf.rotationRad,
                                         ColorRGBA::White(), depth);
        if (!drew) {
            SpriteDrawCmd fb{};
            fb.x = bulletDrawX; fb.y = bulletDrawY;
            fb.w = 24.0f * std::fabs(bxf.scaleX);
            fb.h = 24.0f * std::fabs(bxf.scaleY);
            fb.originX = 0.5f; fb.originY = 0.5f;
            fb.rotationRad = bxf.rotationRad;
            fb.color = ColorRGBA::FromU32(0xFFE066FFu);
            fb.depth = depth;
            renderer_->Submit(fb);
        }
    }

    // 7b. Render transient enemy/BOSS projectiles, missiles, boomerangs, and persistent puddles/holes
    for (const auto& tp : SpriteAnimSystem::GetTransientProjectiles()) {
        if (tp.spriteName.empty() || tp.alpha <= 0.004f) continue;
        float tx = tp.x;
        float ty = tp.y;
        if (tp.trackKey != 0u) {
            auto pit = prevTransientProjPos_.find(tp.trackKey);
            if (pit != prevTransientProjPos_.end()) {
                const float jumpSq = (tp.x - pit->second.first) * (tp.x - pit->second.first) +
                                     (tp.y - pit->second.second) * (tp.y - pit->second.second);
                if (jumpSq <= 240.0f * 240.0f) {
                    interpPoint(pit->second.first, pit->second.second, tp.x, tp.y, tx, ty);
                }
            }
        }
        tx += camShakeX;
        ty += camShakeY;
        int frame = std::max(0, tp.frame);
        if (sprites_) {
            if (const SpriteMeta* sm = sprites_->FindSprite(tp.spriteName)) {
                if (!sm->frames.empty()) {
                    frame = std::clamp(frame, 0, static_cast<int>(sm->frames.size()) - 1);
                }
            }
        }
        const float depth = 185.0f - static_cast<float>(tp.gridRow) * 20.0f + tp.depthOffset;
        const ColorRGBA col{1.0f, 1.0f, 1.0f, std::clamp(tp.alpha, 0.0f, 1.0f)};
        const bool drew = sprites_ &&
                          sprites_->DrawSprite(tp.spriteName, frame, tx, ty,
                                               tp.scaleX, tp.scaleY, tp.rotationRad, col, depth);
        if (!drew) {
            SpriteDrawCmd fb{};
            fb.x = tx;
            fb.y = ty;
            fb.w = 24.0f;
            fb.h = 24.0f;
            fb.originX = 0.5f;
            fb.originY = 0.5f;
            fb.rotationRad = tp.rotationRad;
            fb.color = ColorRGBA{1.0f, 0.45f, 0.25f, col.a};
            fb.depth = depth;
            renderer_->Submit(fb);
        }
    }

    // 8. Collectible flames (spr_flame_small when value < 25 per obj_goblet_lamp/Other_11.gml) + 30-frame FlyingFlameOrb
    int flameFrameCount = 10;
    int smallFlameFrameCount = 10;
    if (sprites_) {
        if (const SpriteMeta* sm = sprites_->FindSprite("spr_flame")) {
            if (!sm->frames.empty()) flameFrameCount = static_cast<int>(sm->frames.size());
        }
        if (const SpriteMeta* smSmall = sprites_->FindSprite("spr_flame_small")) {
            if (!smSmall->frames.empty()) smallFlameFrameCount = static_cast<int>(smSmall->frames.size());
        } else {
            smallFlameFrameCount = flameFrameCount;
        }
    }
    for (const auto& fl : battle_.GetFlames()) {
        if (fl.collected) continue;
        const float flAlpha = std::clamp(SpriteAnimSystem::GetFlameAlpha(fl.id), 0.0f, 1.0f);
        if (flAlpha <= 0.004f) continue;
        const bool isSmallFlame = (fl.value < 25);
        const char* flSpr = isSmallFlame ? "spr_flame_small" : "spr_flame";
        const int flFrames = isSmallFlame ? smallFlameFrameCount : flameFrameCount;
        const int animFrame = static_cast<int>((appTick_ / 4u) % static_cast<uint64_t>(std::max(1, flFrames)));
        float flameDrawX = fl.x;
        float flameDrawY = fl.y;
        auto fit = prevFlamePos_.find(fl.id);
        if (fit != prevFlamePos_.end()) {
            interpPoint(fit->second.first, fit->second.second, fl.x, fl.y,
                        flameDrawX, flameDrawY);
        }
        flameDrawX += camShakeX;
        flameDrawY += camShakeY;
        if (!sprites_ || !sprites_->DrawSprite(flSpr, animFrame, flameDrawX, flameDrawY,
                                               1.60f, 1.60f, 0.0f, ColorRGBA{1.0f, 1.0f, 1.0f, flAlpha}, -50.0f)) {
            const uint32_t fa = static_cast<uint32_t>(std::lround(255.0f * flAlpha)) & 0xFFu;
            DrawRoundedPanel({flameDrawX - 24.0f, flameDrawY - 24.0f, 48.0f, 48.0f},
                             0xFF9F1C00u | fa, 24.0f, -50.0f);
        }
    }
    for (const auto& ff : flyingFlames_) {
        if (!sprites_) continue;
        const bool isSmallFlame = (ff.value < 25);
        const char* flSpr = isSmallFlame ? "spr_flame_small" : "spr_flame";
        const int flFrames = isSmallFlame ? smallFlameFrameCount : flameFrameCount;
        const float visualAge = std::max(0.0f, static_cast<float>(ff.age) + (renderAlpha - 1.0f));
        const float t = EaseOutQuad(visualAge / static_cast<float>(std::max(1, ff.duration)));
        const float fx = ff.startX + (420.0f - ff.startX) * t;
        const float fy = ff.startY + (70.0f - ff.startY) * t;
        const float sc = 1.60f * (1.0f - 0.30f * t);
        const int ffFrame = static_cast<int>((appTick_ / 3u) % static_cast<uint64_t>(std::max(1, flFrames)));
        sprites_->DrawSprite(flSpr, ffFrame, fx, fy,
                             sc, sc, 0.0f, {1.0f, 1.0f, 1.0f, 1.0f - 0.25f * t}, -235.0f);
    }
    for (const auto& v : activeVfx_) {
        if (!sprites_) continue;
        const SpriteMeta* sm = sprites_->FindSprite(v.spriteName);
        int frame = 0;
        if (sm && !sm->frames.empty()) {
            frame = (v.age * static_cast<int>(sm->frames.size())) / std::max(1, v.duration);
        }
        sprites_->DrawSprite(v.spriteName, frame, v.x + camShakeX, v.y + camShakeY, v.scale, v.scale, 0.0f,
                             ColorRGBA::White(), -70.0f);
    }
    if (text_) {
        for (const auto& fl : floatingLabels_) {
            const float visualY = fl.y + 0.85f * (1.0f - renderAlpha);
            text_->DrawTextStyled(fl.text, fl.x, visualY, 22.0, fl.argb, 120.0,
                                  TextStyleSpec::HudDigit(true), -236.0f, true, true);
        }
    }

    // ==================== 9. Authentic Upstream Battle Seed Bank HUD ====================
    const int slotCount = static_cast<int>(slots.size());
    const bool showHotkeys = (deviceType_ == "2in1" || !lastInput_.lastWasTouch);

    if (sprites_) {
        const float shakeX = (screenShakeEnabled && flameWarningTicks_ > 0)
            ? (std::sin(static_cast<float>(flameWarningTicks_) * 1.4f) * 6.0f)
            : 0.0f;
        const ColorRGBA flameTint = (flameWarningTicks_ > 0)
            ? ColorRGBA{1.0f, 0.62f, 0.62f, 1.0f}
            : ColorRGBA::White();
        sprites_->DrawSprite("spr_flame_indicator", 0, kBattleFlameBoxX + shakeX, kBattleFlameBoxY,
                             0.9f, 0.9f, 0.0f, flameTint, -210.0f);

        if (slotCount <= 14) {
            sprites_->DrawSprite("spr_slot_top", 0,
                                 kBattleFlameBoxX + 83.0f * 1.8f, 0.0f,
                                 40.0f + 45.0f * static_cast<float>(std::max(1, slotCount) - 1), 1.8f,
                                 0.0f, ColorRGBA::White(), -209.0f);
        } else {
            sprites_->DrawSprite("spr_slot_top", 0,
                                 kBattleFlameBoxX + 83.0f * 1.8f, 0.0f,
                                 40.0f + 45.0f * 14.0f, 1.8f,
                                 0.0f, ColorRGBA::White(), -209.0f);
            const float cornerX = kBattleFlameBoxX + 83.0f * 1.8f + 80.0f + 90.0f * 14.0f;
            sprites_->DrawSprite("spr_slot_corner", 0, cornerX, 0.0f, 0.9f, 0.9f,
                                 0.0f, ColorRGBA::White(), -209.0f);
            sprites_->DrawSprite("spr_slot_right", 0, cornerX - 1.0f, 18.0f * 1.8f,
                                 0.9f, 59.0f * static_cast<float>(slotCount - 14),
                                 0.0f, ColorRGBA::White(), -209.0f);
        }
    }
    if (text_) {
        char flBuf[32];
        std::snprintf(flBuf, sizeof(flBuf), "%d", battle_.GetFlame());
        const double fSize = (flamePopTicks_ > 0) ? 28.5 : 25.0;
        const uint32_t fCol = (flameWarningTicks_ > 0) ? 0xFFD91818u : 0xFF231307u;
        text_->DrawTextStyled(flBuf, 425.0f, 143.0f, fSize, fCol, 128.0,
                              TextStyleSpec::FlameCount(), -220.0f, true, true);
    }

    for (size_t i = 0; i < slots.size(); ++i) {
        const float cx = BattleSlotX(static_cast<int>(i));
        const float cy = BattleSlotY(static_cast<int>(i));
        const int cost = battle_.GetEffectiveSlotCost(i);
        const bool isMagicChicken = (slots[i].cardId == "magic_chicken");
        const bool magicChickenReady = (!isMagicChicken || !prevPlacedCardId.empty());
        const bool affordable = magicChickenReady && (battle_.GetFlame() >= cost);
        const bool selected = (static_cast<int>(i) == heldSlotIdx_);
        const bool hov = Rect{cx - 44.0f, cy - 58.0f, 88.0f, 116.0f}
                             .Contains(lastInput_.mouseX, lastInput_.mouseY);
        const std::string hkLabel = showHotkeys ? GetSlotHotkeyLabel(static_cast<int>(i)) : std::string();

        if (screenFlashEnabled && i < slotReadyFlashTicks_.size() && slotReadyFlashTicks_[i] > 0) {
            DrawRoundedPanel({cx - 46.0f, cy - 61.0f, 92.0f, 122.0f},
                             0xFFF275B0u, 12.0f, -208.0f);
        }

        const std::string& iconOvId = (isMagicChicken && !prevPlacedCardId.empty())
            ? prevPlacedCardId : std::string();
        const int iconOvShape = (isMagicChicken && !prevPlacedCardId.empty())
            ? prevPlacedCardShape : -1;

        DrawCardWidget(slots[i].cardId, slots[i].shape, slots[i].star,
                       cx, cy, 0.33f, -212.0f,
                       false, selected, hov, true, affordable,
                       slots[i].cooldownRemaining, slots[i].maxCooldown,
                       hkLabel, cost, iconOvId, iconOvShape);
    }

    // Four-tier shovel slot & icon
    float shovelX = 0.0f, shovelY = 0.0f;
    GetBattleShovelAnchor(slotCount, shovelX, shovelY);
    const std::string shovelSpr = progression_.GetShovelSpriteName(saveData_);
    if (sprites_) {
        sprites_->DrawSprite("spr_shovel_slot", slotCount > 14 ? 1 : 0, shovelX, shovelY,
                             1.8f, 1.8f, 0.0f,
                             holdingShovel_ ? ColorRGBA{1.0f, 0.88f, 0.58f, 1.0f} : ColorRGBA::White(),
                             -210.0f);
        if (!holdingShovel_) {
            sprites_->DrawSprite(shovelSpr, 0, shovelX + 85.0f, shovelY + 85.0f,
                                 1.8f, 1.8f, 0.0f, ColorRGBA::White(), -214.0f);
        }
    }

    // Minimal original-style speed text (top-left, comfortable 26px left margin) and small Menu button (top-right).
    if (text_) {
        const char* spdText = (speedMultiplier_ >= 2) ? "加速:开（shift）" : "加速:关（shift）";
        text_->DrawTextStyled(spdText, 26.0f, 25.0f, 20.0, 0xFFFFFFFFu, 280.0,
                              TextStyleSpec::Button(false), -220.0f);
    }
    {
        const Rect menuR = SpriteBounds("spr_common_button", 1810.0f, 44.0f, 0.55f, 0.55f);
        const bool menuHov = menuR.Contains(lastInput_.mouseX, lastInput_.mouseY);
        DrawCommonButton(1810.0f, 44.0f, 0.55f, "菜单", menuHov, false, -220.0f, 16.0);
    }

    if (battle_.IsPaused() && !pauseMenuOpen_ && !awaitingInitialPlayerPlacement_ &&
        battle_.GetOutcome() == BattleOutcome::InProgress) {
        if (pauseDim) {
            DrawRoundedPanel({0.0f, 0.0f, kLogicalWidth, kLogicalHeight}, 0x00000080u, 0.0f, -224.0f);
        }
        if (text_) {
            text_->DrawTextStyled("暂停中", 960.0f, 540.0f, 30.0, 0xFFFFFFFFu, 220.0,
                                  TextStyleSpec::Title(true), -225.0f, true, true);
        }
    }

    if (screenFlashEnabled && screenFlashTicks_ > 0 && battle_.GetOutcome() == BattleOutcome::InProgress) {
        const float flashAlpha = std::clamp(
            0.45f * (static_cast<float>(screenFlashTicks_) / static_cast<float>(std::max(1, screenFlashMaxTicks_))),
            0.0f, 0.65f);
        const uint32_t alphaByte = static_cast<uint32_t>(std::lround(flashAlpha * 255.0f)) & 0xFFu;
        DrawRoundedPanel({0.0f, 0.0f, kLogicalWidth, kLogicalHeight},
                         (screenFlashRgb_ & 0xFFFFFF00u) | alphaByte, 0.0f, -380.0f);
    }

    // ==================== 10. Bottom-Right Wave Progress Bar ====================
    // Upstream objects/obj_level_progress_bar/Draw_0.gml:1-124 & Step_2.gml:1-16:
    // Pioneer (1..eliteWave) & Elite (eliteWave+1..totW) 2-segment subwave-synced progress + flags;
    // completely hide bar/flags/wave-digits during BOSS stage, leaving only level name + 2-char colored difficulty!
    if (activeBosses.empty() && fallbackBoss != nullptr) {
        activeBosses.push_back(fallbackBoss);
    }
    if (sprites_ || text_) {
        // Keep 24.6px right margin for spr_level_progress_bg_right (53 * 1.8 = 95.4px wide).
        const float px = 1800.0f;
        const float py = 1048.0f;
        const BattleWaveProgressInfo wp = SpriteAnimSystem::QueryBattleWaveProgress(battle_);
        const bool allowEliteAndBoss = isCustomLabBattle_ || saveData_.eliteUnlocked;
        const bool isBossStage = allowEliteAndBoss && (!activeBosses.empty() || wp.inBossStage);

        if (!isBossStage && sprites_) {
            const float prog = std::clamp(wp.segmentProgress, 0.0f, 1.0f);

            sprites_->DrawSprite("spr_level_progress_bg_right", 0, px, py, 1.8f, 1.8f, 0.0f, ColorRGBA::White(), -210.0f);
            sprites_->DrawSprite("spr_level_progress_bg_middle", 0, px, py, 65.0f, 0.9f, 0.0f, ColorRGBA::White(), -210.0f);
            sprites_->DrawSprite("spr_level_progress_bg_left", 0, px - 260.0f, py, 0.9f, 0.9f, 0.0f, ColorRGBA::White(), -210.0f);

            if (prog > 0.001f) {
                sprites_->DrawSprite("spr_level_progress_bar", 0, px + 3.6f, py,
                                     130.0f * prog + 1.8f, 1.8f, 0.0f, ColorRGBA::White(), -212.0f);
            }
            const int flags = std::clamp(wp.segmentTotalWaves, 1, 16);
            const float interval = 260.0f / static_cast<float>(flags);
            for (int i = 0; i < flags; ++i) {
                const float fy = (i < wp.completedWavesInSegment) ? py : (py + 15.0f);
                sprites_->DrawSprite("spr_level_progress_flag", 0,
                                     px - static_cast<float>(i + 1) * interval, fy,
                                     0.45f, 0.45f, 0.0f, ColorRGBA::White(), -213.0f);
            }
            sprites_->DrawSprite("spr_level_progress_icon", 0, px - 260.0f * prog, py,
                                 0.9f, 0.9f, 0.0f, ColorRGBA::White(), -214.0f);

            const int dispW = std::max(0, wp.displayWaveNumber);
            sprites_->DrawSprite("spr_level_wave_text", 0, px - 340.0f, py - 40.0f,
                                 1.8f, 1.8f, 0.0f, ColorRGBA::White(), -212.0f);
            if (dispW < 10) {
                sprites_->DrawSprite("spr_level_wave_number", dispW % 10, px - 340.0f, py - 40.0f,
                                     1.8f, 1.8f, 0.0f, ColorRGBA::White(), -213.0f);
            } else {
                sprites_->DrawSprite("spr_level_wave_number", (dispW / 10) % 10, px - 350.0f, py - 40.0f,
                                     1.8f, 1.8f, 0.0f, ColorRGBA::White(), -213.0f);
                sprites_->DrawSprite("spr_level_wave_number", dispW % 10, px - 330.0f, py - 40.0f,
                                     1.8f, 1.8f, 0.0f, ColorRGBA::White(), -213.0f);
            }
        }

        if (text_) {
            const int diff = std::clamp(progression_.GetGameDifficulty(saveData_), 0, 3);
            static constexpr const char* kShortDiffNames[4] = {"美味", "火山", "浮空", "星际"};
            static constexpr uint32_t kShortDiffColors[4] = {
                0xFF00FF00u, // c_lime
                0xFF00FFFFu, // c_aqua
                0xFFFF3B30u, // c_red
                0xFFC864FFu, // c_purple
            };
            float nameW = 0.0f, nameH = 0.0f;
            text_->MeasureText(activeBattleNode_.name, 17.5, 220.0, TextStyleSpec::Button(false), nameW, nameH);
            text_->DrawTextStyled(activeBattleNode_.name, px - 250.0f, py - 42.0f, 17.5,
                                  0xFFFFFFFFu, 220.0,
                                  TextStyleSpec::Button(false), -214.0f, false, true);
            text_->DrawTextStyled(kShortDiffNames[diff], px - 236.0f + nameW, py - 42.0f, 17.5,
                                  kShortDiffColors[diff], 80.0,
                                  TextStyleSpec::Button(false), -214.0f, false, true);
        }
    }

    // 10b. Upstream obj_huge_wave_text banner (spr_huge_wave: frame 1 = elite wave, frame 0 = huge wave)
    if (hugeWaveBannerActive_ && hugeWaveBannerAlpha_ > 0.004f && sprites_) {
        const float bs = 1.8f * std::max(0.05f, hugeWaveBannerScale_);
        const int bFrame = hugeWaveBannerElite_ ? 1 : 0;
        sprites_->DrawSprite("spr_huge_wave", bFrame, 960.0f, 540.0f,
                             bs, bs, 0.0f,
                             ColorRGBA{1.0f, 1.0f, 1.0f, std::clamp(hugeWaveBannerAlpha_, 0.0f, 1.0f)},
                             -248.0f);
    }

    // ==================== 11. Authentic Stacked BOSS HP Bar(s) (obj_boss_hpbar) ====================
    if (!activeBosses.empty() && sprites_) {
        const bool multiBoss = (activeBosses.size() >= 2);
        const float bx = multiBoss ? 600.0f : 540.0f;
        const float barW = 540.0f;
        const size_t maxBars = std::min<size_t>(activeBosses.size(), 3);
        for (size_t bi = 0; bi < maxBars; ++bi) {
            const EnemyBase* boss = activeBosses[bi];
            const float by = 1022.0f - static_cast<float>(bi) * 40.0f;
            const float hpRate = std::clamp(boss->hp / std::max(1.0f, boss->maxHp), 0.0f, 1.0f);

            DrawRoundedPanel({bx, by + 2.0f, barW + 26.0f, 28.0f}, 0x032E4FD8u, 6.0f, -238.0f);
            sprites_->DrawSprite("spr_boss_hpbar_bar", 0, bx, by + 16.0f,
                                 ((barW + 30.0f) * hpRate) * 0.5f, 1.8f, 0.0f, ColorRGBA::White(), -240.0f);
            if (!multiBoss) {
                sprites_->DrawSprite("spr_boss_hpbar_icon_bg", 0, bx, by, 0.9f, 0.9f, 0.0f, ColorRGBA::White(), -241.0f);
            }
            sprites_->DrawSprite("spr_boss_hpbar_left", 0, bx, by + 16.0f, 0.45f, 0.45f, 0.0f, ColorRGBA::White(), -242.0f);
            sprites_->DrawSprite("spr_boss_hpbar_middle", 0, bx + 16.2f, by + 16.0f, barW / 3.0f, 1.8f, 0.0f, ColorRGBA::White(), -242.0f);
            sprites_->DrawSprite("spr_boss_hpbar_right", 0, bx + 16.2f + barW, by + 16.0f, 0.9f, 0.9f, 0.0f, ColorRGBA::White(), -242.0f);
            if (!multiBoss) {
                sprites_->DrawSprite("spr_boss_hpbar_name", 0, bx, by - 14.0f, 0.9f, 0.9f, 0.0f, ColorRGBA::White(), -242.0f);
                sprites_->DrawSprite(BossAvatarSprite(catalog_, boss->enemyId), 0, bx - 46.0f, by,
                                     1.45f, 1.45f, 0.0f, ColorRGBA::White(), -243.0f);
            } else {
                // Upstream obj_boss_hpbar/Draw_0.gml:43-51 places nameplate to the left of each stacked bar.
                sprites_->DrawSprite("spr_boss_hpbar_name", 0, bx - 135.0f, by + 28.0f, 0.9f, 0.9f, 0.0f,
                                     ColorRGBA::White(), -242.0f);
            }

            if (text_) {
                if (!multiBoss) {
                    text_->DrawTextStyled(boss->name, bx + 70.0f, by - 26.0f, 19.0, 0xFFFFF3C4u,
                                          220.0, TextStyleSpec::Body(true), -244.0f, true, true);
                } else {
                    text_->DrawTextStyled(boss->name, bx - 66.0f, by + 16.0f, 17.5, 0xFFFFF3C4u,
                                          136.0, TextStyleSpec::Body(true), -244.0f, true, true);
                }
                char hpStr[96];
                std::snprintf(hpStr, sizeof(hpStr), "%.0f / %.0f (%d%%)",
                              std::max(0.0f, boss->hp), boss->maxHp,
                              static_cast<int>(std::round(hpRate * 100.0f)));
                const float barCenterX = bx + (16.2f + barW) * 0.5f;
                text_->DrawTextStyled(hpStr, barCenterX, by + 16.0f, 18.5, 0xFFFFFFFFu,
                                      barW, TextStyleSpec::HudDigit(true), -244.0f, true, true);
            }
        }
    }

    // 11b. BattlePlayerSystem: handheld weapon (0-px synced with platform interp & camShake),
    //      active gem HUD/cooldowns, release banners, and gem FX.
    playerSys_.Render(renderer_, sprites_, text_, battle_, lastInput_, appTick_,
                      camShakeX, camShakeY, interpPlayerWorldX, interpPlayerWorldY);

    // 12. Auto-pause protagonist placement tip, ground ghost & pointer follower (both 1.6f per obj_player_character).
    if (awaitingInitialPlayerPlacement_ && !pauseMenuOpen_ && sprites_) {
        const std::string pspr = playerSys_.GetPlayerSpriteName();
        const GridCoord agc = battle_.WorldToGrid(lastInput_.mouseX, lastInput_.mouseY + 35.0f);
        if (agc.valid && playerSys_.CanDeployAt(battle_, agc.col, agc.row)) {
            const WorldPos wp = battle_.GridToWorld(agc.col, agc.row);
            sprites_->DrawSprite(pspr, 0, wp.x, wp.y + 22.0f, 1.6f, 1.6f, 0.0f,
                                 ColorRGBA{1.0f, 1.0f, 1.0f, 0.5f}, 310.0f);
        }
        sprites_->DrawSprite(pspr, 0, lastInput_.mouseX, lastInput_.mouseY, 1.6f, 1.6f, 0.0f,
                             ColorRGBA::White(), -300.0f);
        sprites_->DrawSprite("spr_place_player_tip", 0, 960.0f, 540.0f, 1.8f, 1.8f, 0.0f,
                             ColorRGBA::White(), -390.0f);
    }

    // 13. Floating Held / Dragged Card or Shovel Follower (scale 1.8, alpha 1.0)
    if (heldSlotIdx_ >= 0 && heldSlotIdx_ < static_cast<int>(slots.size()) && sprites_) {
        const bool showFollower = draggingAction_ || !lastInput_.lastWasTouch;
        if (showFollower) {
            const auto& heldSlot = slots[static_cast<size_t>(heldSlotIdx_)];
            const std::string followerSpr =
                (heldSlot.cardId == "magic_chicken" && !prevPlacedCardId.empty())
                    ? CardSpriteName(prevPlacedCardId, prevPlacedCardShape)
                    : CardSpriteName(heldSlot.cardId, heldSlot.shape);
            sprites_->DrawSprite(followerSpr, 0,
                                 lastInput_.mouseX, lastInput_.mouseY,
                                 1.8f, 1.8f, 0.0f, ColorRGBA::White(), -300.0f);
        }
    } else if (holdingShovel_ && sprites_) {
        sprites_->DrawSprite(shovelSpr, 0, lastInput_.mouseX, lastInput_.mouseY,
                             1.6f, 1.6f, -0.22f, ColorRGBA::White(), -300.0f);
    }

    // ==================== 14. Authentic spr_pause_menu Dialog ====================
    if (pauseMenuOpen_) {
        if (pauseDim) {
            DrawRoundedPanel({0.0f, 0.0f, kLogicalWidth, kLogicalHeight}, 0x00000080u, 0.0f, -400.0f);
        }
        if (sprites_) {
            sprites_->DrawSprite("spr_pause_menu", 0, 960.0f, 540.0f, 1.5f, 1.5f, 0.0f,
                                 ColorRGBA::White(), -410.0f);
        } else {
            DrawRoundedPanel({690.0f, 365.0f, 540.0f, 350.0f}, 0x261B12F5u, 24.0f, -410.0f);
        }
        if (text_) {
            text_->DrawTextStyled("游戏暂停", 960.0f, 402.0f, 28.0, 0xFFFFFFFFu,
                                  320.0, TextStyleSpec::Title(true), -415.0f, true, true);
            const int totalSec = static_cast<int>(battle_.GetBattleTick() / 60u);
            char timeBuf[64];
            std::snprintf(timeBuf, sizeof(timeBuf), "耗时：%d分%d秒", totalSec / 60, totalSec % 60);
            char lossBuf[64];
            std::snprintf(lossBuf, sizeof(lossBuf), "卡片损失：%d", battle_.GetCardLossCount());
            text_->DrawTextStyled(activeBattleNode_.name, 960.0f, 475.0f, 21.0, 0xFF33210Eu,
                                  340.0, TextStyleSpec::InkOnLight(true), -415.0f, true, true);
            text_->DrawTextStyled(timeBuf, 960.0f, 505.0f, 20.0, 0xFF33210Eu,
                                  340.0, TextStyleSpec::InkOnLight(true), -415.0f, true, true);
            text_->DrawTextStyled(lossBuf, 960.0f, 535.0f, 20.0, 0xFF33210Eu,
                                  340.0, TextStyleSpec::InkOnLight(true), -415.0f, true, true);
        }

        auto drawPauseBtn = [&](float cx, float cy, const std::string& label) {
            const Rect r = SpriteBounds("spr_common_button", cx, cy, 0.75f, 0.75f);
            const bool hov = r.Contains(lastInput_.mouseX, lastInput_.mouseY);
            DrawCommonButton(cx, cy, 0.75f, label, hov, false, -420.0f, 19.0);
        };
        drawPauseBtn(960.0f - 75.0f, 540.0f + 70.0f,  "退出游戏");
        drawPauseBtn(960.0f + 75.0f, 540.0f + 70.0f,  "重新开始");
        drawPauseBtn(960.0f - 75.0f, 540.0f + 120.0f, "设置");
        drawPauseBtn(960.0f + 75.0f, 540.0f + 120.0f, "继续游戏");

        if (pauseConfirmMode_ != 0) {
            DrawConfirmDialog(
                960.0f, 540.0f,
                pauseConfirmMode_ == 1 ? "退出确认" : "重开确认",
                pauseConfirmMode_ == 1 ? "确定要退出吗？\n你的进度不会被保存。"
                                       : "确定要重新开始本关吗？",
                lastInput_, -450.0f);
        }
    }

    // ==================== 15. Authentic Two-Stage Victory / Defeat Settlement ====================
    if (battle_.GetOutcome() != BattleOutcome::InProgress) {
        const bool win = (battle_.GetOutcome() == BattleOutcome::Victory);
        const uint32_t veilRgba = (win && settlementStage_ == 1) ? 0x000000DEu : 0x000000B2u;
        DrawRoundedPanel({0.0f, 0.0f, kLogicalWidth, kLogicalHeight}, veilRgba, 0.0f, -500.0f);

        if (win && settlementStage_ == 1) {
            // Second stage: left stats / right rewards with deep translucent cards & crisp dark-outlined text.
            if (text_) {
                auto cardName = [this](const std::string& id) -> std::string {
                    if (const CardDef* cd = catalog_.FindCard(id)) return cd->GetShape(0).name;
                    return id;
                };
                auto weaponName = [this](const std::string& id) -> std::string {
                    if (const WeaponDef* wd = progression_.FindWeapon(id)) return wd->name;
                    return id;
                };
                auto gemName = [this](const std::string& id) -> std::string {
                    if (const GemDef* gd = progression_.FindGem(id)) return gd->name;
                    return id;
                };
                auto matName = [this](const std::string& id) -> std::string {
                    if (const MaterialDef* md = progression_.FindMaterial(id)) return md->name;
                    return id;
                };
                std::vector<std::string> rightLines;
                bool yellowLast = false;
                if (const MapNodeMeta* meta = progression_.FindMapNodeMeta(activeBattleNode_.id)) {
                    if (meta->hasParsedDropTable) {
                        const LevelDropTable& drops = lastVictoryFirstClear_
                            ? meta->firstClearDrops : meta->repeatDrops;
                        rightLines.push_back("金币（" + std::to_string(drops.gold) + "）");
                        if (lastVictoryFirstClear_) {
                            rightLines.push_back("技能：" + std::to_string(drops.skillLevelUnlock) + "级");
                            std::string itemLine;
                            for (const auto& it : drops.items) {
                                itemLine += matName(it.first) + "（" + std::to_string(it.second) + "） ";
                            }
                            if (!itemLine.empty()) rightLines.push_back(itemLine);
                            rightLines.push_back("等级：" + std::to_string(drops.playerLevelUnlock) + "级");
                            std::string cardLine;
                            for (const auto& cid : drops.cardUnlocks) cardLine += cardName(cid) + " ";
                            if (!cardLine.empty()) rightLines.push_back("卡片解锁：" + cardLine);
                            std::string weaponLine;
                            for (const auto& wid : drops.weaponUnlocks) weaponLine += weaponName(wid) + " ";
                            if (!weaponLine.empty()) rightLines.push_back("武器解锁：" + weaponLine);
                            std::string gemLine;
                            for (const auto& gid : drops.gemUnlocks) gemLine += gemName(gid) + " ";
                            if (!gemLine.empty()) rightLines.push_back("宝石解锁：" + gemLine);
                        } else {
                            std::string itemLine;
                            for (const auto& it : drops.items) {
                                itemLine += matName(it.first) + "（" + std::to_string(it.second) + "） ";
                            }
                            if (!itemLine.empty()) rightLines.push_back(itemLine);
                        }
                    }
                }
                if (rightLines.empty()) {
                    rightLines.push_back("金币（" + std::to_string(std::max(200, lastVictorySummary_.goldGranted)) + "）");
                    if (lastVictorySummary_.expGranted > 0) {
                        rightLines.push_back("经验：+" + std::to_string(lastVictorySummary_.expGranted));
                    }
                    std::string materialLine;
                    for (const auto& kv : lastVictorySummary_.grantedMaterials) {
                        materialLine += matName(kv.first) + "（" + std::to_string(kv.second) + "） ";
                    }
                    if (!materialLine.empty()) rightLines.push_back(materialLine);
                    rightLines.push_back("等级：" + std::to_string(lastVictorySummary_.newPlayerLevel) + "级");
                    if (!lastVictorySummary_.unlockedCards.empty()) {
                        std::string cardLine;
                        for (const auto& cid : lastVictorySummary_.unlockedCards) cardLine += cardName(cid) + " ";
                        rightLines.push_back("卡片解锁：" + cardLine);
                    }
                    if (!lastVictorySummary_.unlockedWeapons.empty()) {
                        std::string weaponLine;
                        for (const auto& wid : lastVictorySummary_.unlockedWeapons) weaponLine += weaponName(wid) + " ";
                        rightLines.push_back("武器解锁：" + weaponLine);
                    }
                    if (!lastVictorySummary_.unlockedGems.empty()) {
                        std::string gemLine;
                        for (const auto& gid : lastVictorySummary_.unlockedGems) gemLine += gemName(gid) + " ";
                        rightLines.push_back("宝石解锁：" + gemLine);
                    }
                }
                const std::string levelId = activeBattleNode_.id;
                if (lastVictoryFirstClear_) {
                    if (levelId == "abyss") {
                        rightLines.push_back("你的铲子已升级为铜铲");
                        yellowLast = true;
                    } else if (levelId == "macchiato_port") {
                        rightLines.push_back("你的铲子已升级为银铲");
                        yellowLast = true;
                    } else if (levelId == "snowcap_volcano") {
                        rightLines.push_back("你的铲子已升级为金铲");
                        yellowLast = true;
                    } else if (levelId == "champagne_island_water") {
                        rightLines.push_back("你已解锁精英段，击败洞君和阿诺各一次以解锁神殿");
                        yellowLast = true;
                    } else if (levelId == "tower_cake_35_3") {
                        rightLines.push_back("你已在背包内的“冒险战绩”中获得勋章");
                        yellowLast = true;
                    }
                }

                // Low-key dark translucent backing panels behind left stats & right rewards
                const float rightH = std::max(204.0f, 82.0f + static_cast<float>(rightLines.size()) * 28.0f);
                DrawRoundedPanel({596.0f, 202.0f, 448.0f, 204.0f}, 0xF0C46C34u, 17.0f, -504.0f);
                DrawRoundedPanel({598.0f, 204.0f, 444.0f, 200.0f}, 0x0D121AD8u, 15.0f, -505.0f);
                DrawRoundedPanel({1166.0f, 202.0f, 616.0f, rightH + 4.0f}, 0xF0C46C34u, 17.0f, -504.0f);
                DrawRoundedPanel({1168.0f, 204.0f, 612.0f, rightH}, 0x0D121AD8u, 15.0f, -505.0f);

                TextStyleSpec outlinedBody = TextStyleSpec::Body(false);
                outlinedBody.outlinePx = 2.0f;
                outlinedBody.outlineArgb = 0xEE090603u;
                outlinedBody.shadowOffsetY = 1.6f;
                outlinedBody.shadowArgb = 0xAA000000u;

                const int totalSec = static_cast<int>(battle_.GetBattleTick() / 60u);
                text_->DrawTextStyled("通关统计", 630.0f, 224.0f, 24.5, 0xFFFFE484u, 380.0,
                                      TextStyleSpec::Title(false), -510.0f);
                char timeLine[96];
                std::snprintf(timeLine, sizeof(timeLine), "通关时间：%d:%02d",
                              totalSec / 60, totalSec % 60);
                char cardLossLine[96];
                std::snprintf(cardLossLine, sizeof(cardLossLine), "卡片损失：%d", battle_.GetCardLossCount());
                char catLossLine[96];
                std::snprintf(catLossLine, sizeof(catLossLine), "猫损失：%d", battle_.GetCatLossCount());
                const int difficulty = progression_.GetGameDifficulty(saveData_);
                const std::string diffLine = "难度：" + progression_.GetDifficultyName(difficulty);
                text_->DrawTextStyled(timeLine, 630.0f, 266.0f, 21.5, 0xFFFFFFFFu, 388.0,
                                      outlinedBody, -510.0f);
                text_->DrawTextStyled(cardLossLine, 630.0f, 296.0f, 21.5, 0xFFFFFFFFu, 388.0,
                                      outlinedBody, -510.0f);
                text_->DrawTextStyled(catLossLine, 630.0f, 326.0f, 21.5, 0xFFFFFFFFu, 388.0,
                                      outlinedBody, -510.0f);
                text_->DrawTextStyled(diffLine, 630.0f, 356.0f, 21.5, 0xFFFFFFFFu, 388.0,
                                      outlinedBody, -510.0f);

                text_->DrawTextStyled("关卡奖励", 1200.0f, 224.0f, 24.5, 0xFFFFE484u, 520.0,
                                      TextStyleSpec::Title(false), -510.0f);
                float ry = 266.0f;
                for (size_t i = 0; i < rightLines.size(); ++i) {
                    const bool isHint = yellowLast && (i + 1 == rightLines.size());
                    const uint32_t col = isHint ? 0xFFFFE680u : 0xFFFFFFFFu;
                    text_->DrawTextStyled(rightLines[i], 1200.0f, ry, 20.5, col, 556.0,
                                          outlinedBody, -510.0f);
                    ry += 28.0f;
                }
                text_->DrawTextStyled("左键点击或按空格键继续……", 960.0f, 990.0f, 24.0, 0xFFFFFFFFu,
                                      520.0, TextStyleSpec::Button(true), -512.0f, true, true);
            }
        } else {
            // First stage: 21-frame win/lose banner held on frame 20 at scale 1.8.
            if (sprites_) {
                const int frame = std::min(20, settlementTimer_ / 4);
                if (win) {
                    sprites_->DrawSprite("spr_win", frame, 960.0f, 540.0f, 1.8f, 1.8f, 0.0f,
                                         ColorRGBA::White(), -510.0f);
                } else {
                    sprites_->DrawSprite("spr_lose", frame, 960.0f, 540.0f, 1.8f, 1.8f, 0.0f,
                                         ColorRGBA::White(), -510.0f);
                }
            }
            if (text_) {
                text_->DrawTextStyled("左键点击或按空格键继续……", 960.0f, 690.0f, 24.0,
                                      0xFFFFFFFFu, 520.0, TextStyleSpec::Body(true), -512.0f, true, true);
                if (!win) {
                    text_->DrawTextStyled("按R重新开始", 960.0f, 720.0f, 22.0,
                                          0xFFFFFFFFu, 420.0, TextStyleSpec::Body(true), -512.0f, true, true);
                }
            }
        }
    }
}

} // namespace fvm
