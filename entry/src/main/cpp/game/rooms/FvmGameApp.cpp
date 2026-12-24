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
constexpr int32_t kKey0 = 2000;
constexpr int32_t kKey1 = 2001;
constexpr int32_t kKey9 = 2009;
constexpr int32_t kKeyQ = 2033;
constexpr int32_t kKeyR = 2034;
constexpr int32_t kKeyShiftLeft = 2047;
constexpr int32_t kKeyShiftRight = 2048;
constexpr int32_t kKeySpace = 2050;
constexpr int32_t kKeyEnter = 2054;
constexpr int32_t kKeyEsc = 2070;
constexpr int32_t kKeyF3 = 2092;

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

float EaseInQuad(float t) {
    t = std::clamp(t, 0.0f, 1.0f);
    return t * t;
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

void FvmGameApp::SetHighFpsInterpChangedCallback(std::function<void(bool)> cb) {
    highFpsInterpChangedFn_ = std::move(cb);
    townPanels_.SetHighFpsInterpChangedCallback([this](bool enabled) {
        if (highFpsInterpChangedFn_) highFpsInterpChangedFn_(enabled);
    });
}

void FvmGameApp::RefreshTaskTipMode() {
    cachedTaskTipMode_ = progression_.ComputeTaskTipMode(saveData_);
}

void FvmGameApp::SnapshotBattleInterpolation() {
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
    prevEnemyPos_.clear();
    prevBulletPos_.clear();
    prevFlamePos_.clear();
    prevGuardPos_.clear();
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
        worldMapModalOpen_ = true;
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
    const int difficulty = progression_.GetGameDifficulty(saveData_);
    hardMode_ = (difficulty >= 1);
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
    hardMode_ = (std::clamp(difficulty, 0, 3) >= 1);
    showPerfBadge_ = showPerfHud;
    pauseDimEnabled_ = pauseDim;
    if (room_ == RoomId::TowerCake) {
        RefreshTowerSelectionPreview();
    }
}

void FvmGameApp::RefreshSaveSlotSummaries() {
    for (int i = 0; i < 5; ++i) {
        saveSlotSummaries_[static_cast<size_t>(i)] = "空存档";
    }
    const std::string writable = fs_ ? fs_->GetWritableDir() : "";
    if (writable.empty()) return;
    for (int slot = 1; slot <= 5; ++slot) {
        const std::string path = writable + "/saves/save" + std::to_string(slot) + ".json";
        SaveData sd{};
        if (SaveManager::LoadFromFile(path, sd, nullptr)) {
            char buf[64];
            std::snprintf(buf, sizeof(buf), "Lv.%d · %d金", sd.playerLevel, sd.gold);
            saveSlotSummaries_[static_cast<size_t>(slot - 1)] = buf;
        }
    }
}

void FvmGameApp::InitFreshSave() {
    saveData_ = SaveData{};
    saveData_.version = 1.8;
    saveData_.playerLevel = 15;
    saveData_.gold = 1200;

    // Ensure Phase 3 starter roster + ProgressionSystem starter unlocks exist on fresh profile
    const char* starterPool[] = {
        "small_fire", "goblet_lamp", "xiao_long_bao", "double_long_bao", "ice_long_bao",
        "triple_wine_rack", "coffee_cup", "water_tea_cup", "coffee_pot", "salad_pult",
        "stinky_tofu_pult", "toast_bread", "chocolate_bread", "wooden_plate", "brazier",
        "mouse_clip", "flour_sack", "coke_bomb", "ice_bucket_bomb", "kettle_bomb", "fishbone",
    };
    for (const char* cid : starterPool) {
        if (catalog_.FindCard(cid)) {
            progression_.UnlockCard(saveData_, cid, catalog_, 3, 0);
        }
    }
    progression_.EnsureStarterUnlocks(saveData_, catalog_);
    progression_.SetGameDifficulty(saveData_, 1);
    saveData_.activeDeck = {
        "small_fire", "xiao_long_bao", "double_long_bao", "ice_long_bao",
        "salad_pult", "toast_bread", "mouse_clip", "flour_sack", "coke_bomb"
    };
}

void FvmGameApp::LoadOrInitSave() {
    const std::string writable = fs_ ? fs_->GetWritableDir() : "";
    activeSaveSlot_ = ReadActiveSlotMarker();
    if (!writable.empty()) {
        const std::string savesDir = writable + "/saves";
        ::mkdir(savesDir.c_str(), 0755);
        saveFilePath_ = savesDir + "/save" + std::to_string(activeSaveSlot_) + ".json";
        std::string err;
        if (SaveManager::LoadFromFile(saveFilePath_, saveData_, &err)) {
            progression_.EnsureStarterUnlocks(saveData_, catalog_);
            if (progression_.GetGameDifficulty(saveData_) >= 0 &&
                saveData_.pcMeta.find("pc_difficulty") == saveData_.pcMeta.end()) {
                progression_.SetGameDifficulty(saveData_, progression_.GetGameDifficulty(saveData_));
            }
            SyncSettingsFromSave();
            selectedDeckIds_ = saveData_.activeDeck;
            RefreshSaveSlotSummaries();
            FVM_LOGI("Loaded existing save slot %d: level=%d gold=%d cards=%zu cleared=%zu",
                     activeSaveSlot_, saveData_.playerLevel, saveData_.gold,
                     saveData_.cards.size(), saveData_.clearedLevels.size());
            return;
        }
    }

    InitFreshSave();
    SyncSettingsFromSave();
    selectedDeckIds_ = saveData_.activeDeck;
    RefreshSaveSlotSummaries();
}

void FvmGameApp::SwitchSaveSlot(int slot1to5) {
    const int slot = std::clamp(slot1to5, 1, 5);
    if (slot == activeSaveSlot_ && !saveFilePath_.empty()) return;
    if (!saveFilePath_.empty()) {
        PersistSave();
    }
    activeSaveSlot_ = slot;
    const std::string writable = fs_ ? fs_->GetWritableDir() : "";
    if (!writable.empty()) {
        const std::string savesDir = writable + "/saves";
        ::mkdir(savesDir.c_str(), 0755);
        saveFilePath_ = savesDir + "/save" + std::to_string(activeSaveSlot_) + ".json";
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
    WriteActiveSlotMarker();
    SyncSettingsFromSave();
    RebuildAvailableCardPool();
    selectedDeckIds_ = saveData_.activeDeck;
    worldMapModalOpen_ = false;
    campPortModalOpen_ = false;
    campPortCloseCountdown_ = 0;
    campPortPendingMapId_.clear();
    islandNoticeOpen_ = false;
    enemyPreviewModalOpen_ = false;
    readyQuitConfirmOpen_ = false;
    towerConfirmOpen_ = false;
    RefreshTaskTipMode();
    PersistSave();
}

std::string FvmGameApp::QuerySaveSlotSummary(int slot1to5) const {
    if (slot1to5 < 1 || slot1to5 > 5) return "";
    return saveSlotSummaries_[static_cast<size_t>(slot1to5 - 1)];
}

void FvmGameApp::PersistSave() {
    if (playerTotalTimeFrames_ > 0 || saveData_.pcMeta.count("pc_player_total_time") > 0) {
        progression_.SetPlayerTotalTimeFrames(saveData_, playerTotalTimeFrames_);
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
    saveData_ = std::move(imported);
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
    outStar = 3;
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
    for (const auto& w : activeLevelCfg_.waves) {
        for (const auto& sw : w.subwaves) {
            for (const auto& sp : sw.spawns) {
                if (sp.enemyId.empty()) continue;
                if (sp.isBoss || catalog_.FindBoss(sp.enemyId) != nullptr) {
                    if (std::find(levelBossIds_.begin(), levelBossIds_.end(), sp.enemyId) == levelBossIds_.end()) {
                        levelBossIds_.push_back(sp.enemyId);
                    }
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

    const int maxSlots = std::clamp(progression_.GetMaxDeckSlots(saveData_), 6,
                                    ProgressionSystem::kAbsoluteMaxDeckSlots);
    const int initialCap = std::min(maxSlots, kReadyVisibleDeckCols);
    if (static_cast<int>(selectedDeckIds_.size()) > initialCap) {
        selectedDeckIds_.resize(static_cast<size_t>(initialCap));
    }
    deckFirstVisibleSlot_ = 0;
}

// ==================== Programmatic & User Navigation ====================

void FvmGameApp::EnterMenu() {
    room_ = RoomId::Menu;
    roomFadeTicks_ = 14;
    pauseMenuOpen_ = false;
    pauseConfirmMode_ = 0;
    enemyPreviewModalOpen_ = false;
    readyQuitConfirmOpen_ = false;
    towerConfirmOpen_ = false;
    worldMapModalOpen_ = false;
    campPortModalOpen_ = false;
    campPortCloseCountdown_ = 0;
    campPortPendingMapId_.clear();
    islandNoticeOpen_ = false;
    awaitingInitialPlayerPlacement_ = false;
    townPanels_.Close();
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
    if (currentMapId_ == "tower_cake") {
        currentMapId_ = "delicious_island";
    }
    LoadCurrentMapNodes();
    room_ = RoomId::Map;
    roomFadeTicks_ = 14;
    pauseMenuOpen_ = false;
    pauseConfirmMode_ = 0;
    enemyPreviewModalOpen_ = false;
    readyQuitConfirmOpen_ = false;
    towerConfirmOpen_ = false;
    worldMapModalOpen_ = false;
    campPortModalOpen_ = false;
    campPortCloseCountdown_ = 0;
    campPortPendingMapId_.clear();
    islandNoticeOpen_ = false;
    returnToTowerCake_ = false;
    isCustomLabBattle_ = false;
    awaitingInitialPlayerPlacement_ = false;
    townPanels_.Close();
    if (sprites_) sprites_->EvictUnusedExcept("maps", "player");
    if (audio_) audio_->PlayBgm("mus_town", 0.55f, true);
    RefreshTaskTipMode();
    TryShowIslandNotice();
    if (initialized_) PersistSave();
}

void FvmGameApp::EnterTowerCake() {
    room_ = RoomId::TowerCake;
    roomFadeTicks_ = 14;
    pauseMenuOpen_ = false;
    pauseConfirmMode_ = 0;
    enemyPreviewModalOpen_ = false;
    readyQuitConfirmOpen_ = false;
    towerConfirmOpen_ = false;
    worldMapModalOpen_ = false;
    campPortModalOpen_ = false;
    campPortCloseCountdown_ = 0;
    campPortPendingMapId_.clear();
    islandNoticeOpen_ = false;
    returnToTowerCake_ = true;
    isCustomLabBattle_ = false;
    awaitingInitialPlayerPlacement_ = false;
    townPanels_.Close();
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
        for (const auto& w : towerPreviewCfg_.waves) {
            for (const auto& sw : w.subwaves) {
                for (const auto& sp : sw.spawns) {
                    if (!sp.enemyId.empty() &&
                        std::find(towerPreviewEnemies_.begin(), towerPreviewEnemies_.end(), sp.enemyId) ==
                            towerPreviewEnemies_.end()) {
                        towerPreviewEnemies_.push_back(sp.enemyId);
                    }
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
    towerConfirmOpen_ = false;
    worldMapModalOpen_ = false;
    campPortModalOpen_ = false;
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
    room_ = RoomId::Ready;
    roomFadeTicks_ = 14;
    PrefetchActiveLevelAssets();
    RefreshTaskTipMode();
    if (audio_) audio_->PlayBgm("mus_readyroom", 0.55f, true);
    if (initialized_) PersistSave();
}

void FvmGameApp::LaunchCustomLevel(const LevelConfig& customCfg, const std::string& customTitle) {
    RebuildAvailableCardPool();
    activeLevelCfg_ = customCfg;
    if (activeLevelCfg_.mapSprite.empty()) {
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
    BuildDefaultDeckForLevel(activeLevelCfg_, 1);
    flyingCards_.clear();
    enemyPreviewModalOpen_ = false;
    readyPreviewPage_ = 0;
    readyQuitConfirmOpen_ = false;
    towerConfirmOpen_ = false;
    worldMapModalOpen_ = false;
    campPortModalOpen_ = false;
    townPanels_.Close();
    battleStartAnimTicks_ = 0;
    deckFirstVisibleSlot_ = 0;
    readyPoolScrollY_ = 0.0f;
    readyPoolScrollTargetY_ = 0.0f;
    PrefetchActiveLevelAssets();
    if (!StartBattle(true)) {
        room_ = RoomId::Ready;
        roomFadeTicks_ = 14;
        if (audio_) audio_->PlayBgm("mus_readyroom", 0.55f, true);
    }
    ShowToast("已载入实验室自定义关卡：" + activeBattleNode_.name, 140);
}

bool FvmGameApp::StartBattle(bool interactivePlayerPlacement) {
    if (!levelLoaded_ || selectedDeckIds_.empty()) return false;

    // Apply active Cookbook recipe stat bonuses to BattleWorld card definitions!
    progression_.ApplyBonusesToBattleWorld(battle_, catalog_, saveData_);

    std::vector<CardSlotSelection> deck;
    deck.reserve(selectedDeckIds_.size());
    for (const auto& cid : selectedDeckIds_) {
        const CardDef* def = battle_.FindCardDef(cid);
        if (!def) def = catalog_.FindCard(cid);
        if (!def) continue;

        int star = 3;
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
    flyingFlames_.clear();
    floatingLabels_.clear();
    ClearBattleInterpolation();

    const uint32_t seed = static_cast<uint32_t>(20261215u + appTick_);
    LevelConfig battleCfg = activeLevelCfg_;
    const int difficulty = progression_.GetGameDifficulty(saveData_);
    const float difficultyHpMul = (difficulty <= 0) ? 0.8f : ((difficulty >= 3) ? 1.2f : 1.0f);
    if (std::fabs(difficultyHpMul - 1.0f) > 0.001f) {
        for (auto& wave : battleCfg.waves) {
            for (auto& sub : wave.subwaves) {
                for (auto& sp : sub.spawns) {
                    sp.hpMultiplier *= difficultyHpMul;
                }
            }
        }
    }
    battle_.InitializeLevel(battleCfg, deck, seed);
    battle_.SetDifficultyHpRatio(hardMode_ ? 0.5f : 0.2f);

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
    room_ = RoomId::Battle;
    roomFadeTicks_ = 14;
    RefreshTaskTipMode();
    ShowToast(activeBattleNode_.name + " · 准备迎战鼠军！", 150);
    UpdateBattleMusic();
    if (initialized_) PersistSave();
    return true;
}

void FvmGameApp::OnBackground() {
    if (room_ == RoomId::Battle && battle_.GetOutcome() == BattleOutcome::InProgress) {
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
        return;
    }
    battle_.SetPaused(paused);
}

bool FvmGameApp::CanConsumeBack() const {
    if (!initialized_) return false;
    if (townPanels_.IsOpen() || enemyPreviewModalOpen_ || campPortModalOpen_ ||
        worldMapModalOpen_ || islandNoticeOpen_) {
        return true;
    }
    return room_ != RoomId::Menu;
}

bool FvmGameApp::HandleBackNavigation() {
    if (!initialized_) return false;
    if (townPanels_.IsOpen()) {
        townPanels_.HandleBack();
        if (!townPanels_.IsOpen()) RefreshTaskTipMode();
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
        campPortCloseCountdown_ = 0;
        campPortPendingMapId_.clear();
        return true;
    }
    if (worldMapModalOpen_) {
        worldMapModalOpen_ = false;
        return true;
    }
    if (room_ == RoomId::TowerCake && towerConfirmOpen_) {
        towerConfirmOpen_ = false;
        return true;
    }
    if (room_ == RoomId::Ready && readyQuitConfirmOpen_) {
        readyQuitConfirmOpen_ = false;
        return true;
    }
    if (room_ == RoomId::Battle) {
        if (battle_.GetOutcome() != BattleOutcome::InProgress) {
            ExitBattleToOrigin();
        } else if (pauseConfirmMode_ != 0) {
            pauseConfirmMode_ = 0;
        } else {
            pauseMenuOpen_ = !pauseMenuOpen_;
            SetPaused(pauseMenuOpen_);
        }
        return true;
    }
    if (room_ == RoomId::Ready) {
        if (returnToTowerCake_) EnterTowerCake();
        else EnterMap();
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
            if (initialized_) PersistSave();
            townPanels_.Open(d.kind, inspectedCardId_);
            return true;
        }
    }
    if (SpriteBounds("spr_quit_btn", anchorX + 35.0f, anchorY - 5.0f, 0.90f, 0.90f).Contains(input.mouseX, input.mouseY)) {
        if (audio_) audio_->PlaySfx("snd_button", 0.78f);
        if (room_ == RoomId::Map || room_ == RoomId::TowerCake) {
            EnterMenu();
        } else if (room_ == RoomId::Ready) {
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

    if (input.lastKeyCode == kKeyEsc || input.rightPressed) {
        worldMapModalOpen_ = false;
        if (audio_) audio_->PlaySfx("snd_button", 0.75f);
        return true;
    }

    if (!input.leftPressed) return true;

    // Original close button: spr_world_map_close_btn @(960+620, 540-410) @1.8
    if (SpriteBounds("spr_world_map_close_btn", 1580.0f, 130.0f, 1.8f, 1.8f)
            .Contains(input.mouseX, input.mouseY)) {
        worldMapModalOpen_ = false;
        if (audio_) audio_->PlaySfx("snd_button", 0.78f);
        return true;
    }

    // Center Delicious Town button: spr_world_map_btn @(960+15, 540-160) @1.8
    if (SpriteBounds("spr_world_map_btn", 975.0f, 380.0f, 1.8f, 1.8f)
            .Contains(input.mouseX, input.mouseY)) {
        if (audio_) audio_->PlaySfx("snd_button", 0.85f);
        worldMapModalOpen_ = false;
        EnterMenu();
        return true;
    }

    auto jumpToChapter = [this](const char* mapId, const char* name, int reqLv) {
        const bool unlocked = progression_.IsShowcaseUnlocked(saveData_, catalog_) ||
                              saveData_.playerLevel >= reqLv ||
                              progression_.IsMapUnlocked(saveData_, mapId);
        if (!unlocked) {
            if (audio_) audio_->PlaySfx("snd_button", 0.65f);
            ShowToast("达到 Lv." + std::to_string(reqLv) + " 解锁【" + name + "】", 145);
            return;
        }
        if (audio_) audio_->PlaySfx("snd_button", 0.88f);
        worldMapModalOpen_ = false;
        if (std::strcmp(mapId, "tower_cake") == 0) {
            EnterTowerCake();
        } else {
            SelectMap(mapId);
            EnterMap();
        }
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

    SpriteDrawCmd veil{};
    veil.x = 0.0f; veil.y = 0.0f;
    veil.w = kLogicalWidth; veil.h = kLogicalHeight;
    veil.color = {0.0f, 0.0f, 0.0f, 0.5f};
    veil.depth = -260.0f;
    renderer_->Submit(veil);

    if (sprites_) {
        sprites_->DrawSprite("spr_world_map_menu", 0, 960.0f, 540.0f, 0.90f, 0.90f, 0.0f, ColorRGBA::White(), -270.0f);
        sprites_->DrawSprite("spr_world_map_name", 0, 1005.0f, 570.0f, 1.80f, 1.80f, 0.0f, ColorRGBA::White(), -274.0f);

        for (const auto& hs : kWorldMapHotspots) {
            const bool hov = SpriteBounds(hs.sprite, hs.cx, hs.cy, hs.scale, hs.scale)
                                 .Contains(lastInput_.mouseX, lastInput_.mouseY);
            const bool unlocked = progression_.IsShowcaseUnlocked(saveData_, catalog_) ||
                                  saveData_.playerLevel >= hs.reqLevel ||
                                  progression_.IsMapUnlocked(saveData_, hs.mapId);
            const ColorRGBA tint = unlocked
                ? (hov ? ColorRGBA{1.0f, 0.96f, 0.78f, 1.0f} : ColorRGBA::White())
                : ColorRGBA{0.55f, 0.55f, 0.60f, 0.78f};
            sprites_->DrawSprite(hs.sprite, 0, hs.cx, hs.cy, hs.scale, hs.scale, 0.0f, tint, -272.0f);
        }

        // Center Delicious Town landmark button
        const bool townHov = SpriteBounds("spr_world_map_btn", 975.0f, 380.0f, 1.8f, 1.8f)
                                 .Contains(lastInput_.mouseX, lastInput_.mouseY);
        sprites_->DrawSprite("spr_world_map_btn", 0, 975.0f, 380.0f, 1.8f, 1.8f, 0.0f,
                             townHov ? ColorRGBA{1.0f, 0.96f, 0.78f, 1.0f} : ColorRGBA::White(), -273.0f);

        // Original close button
        const bool closeHov = SpriteBounds("spr_world_map_close_btn", 1580.0f, 130.0f, 1.8f, 1.8f)
                                  .Contains(lastInput_.mouseX, lastInput_.mouseY);
        sprites_->DrawSprite("spr_world_map_close_btn", 0, 1580.0f, 130.0f, 1.8f, 1.8f, 0.0f,
                             closeHov ? ColorRGBA{1.0f, 0.92f, 0.72f, 1.0f} : ColorRGBA::White(), -280.0f);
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
            if (!targetMap.empty()) {
                SelectMap(targetMap);
                EnterMap();
            }
        }
        return true;
    }
    if (input.lastKeyCode == kKeyEsc || input.rightPressed) {
        campPortModalOpen_ = false;
        campPortCloseCountdown_ = 0;
        campPortPendingMapId_.clear();
        if (audio_) audio_->PlaySfx("snd_button", 0.75f);
        return true;
    }
    if (!input.leftPressed) return true;

    // Close button: spr_camp_port_close_btn @(960+780, 540-480) @1.8
    if (SpriteBounds("spr_camp_port_close_btn", 1740.0f, 60.0f, 1.8f, 1.8f)
            .Contains(input.mouseX, input.mouseY)) {
        campPortModalOpen_ = false;
        campPortCloseCountdown_ = 0;
        campPortPendingMapId_.clear();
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
    if (renderer_) {
        SpriteDrawCmd veil{};
        veil.x = 0.0f; veil.y = 0.0f;
        veil.w = kLogicalWidth; veil.h = kLogicalHeight;
        veil.color = {0.0f, 0.0f, 0.0f, 0.5f};
        veil.depth = -260.0f;
        renderer_->Submit(veil);
    }
    sprites_->DrawSprite("spr_camp_port_bg", 0, 960.0f, 540.0f, 1.0f, 1.0f, 0.0f, ColorRGBA::White(), -270.0f);

    const bool desHov = SpriteBounds("spr_camp_port_desert_btn", 370.0f, 650.0f, 1.8f, 1.8f)
                            .Contains(lastInput_.mouseX, lastInput_.mouseY);
    sprites_->DrawSprite("spr_camp_port_desert_btn", desHov ? 1 : 0, 370.0f, 650.0f,
                         1.8f, 1.8f, 0.0f, ColorRGBA::White(), -274.0f);

    const bool snowUnlocked =
        progression_.IsShowcaseUnlocked(saveData_, catalog_) || saveData_.playerLevel >= 20;
    const bool snowHov = SpriteBounds("spr_camp_port_snowymountain_btn", 720.0f, 250.0f, 1.8f, 1.8f)
                             .Contains(lastInput_.mouseX, lastInput_.mouseY);
    sprites_->DrawSprite("spr_camp_port_snowymountain_btn",
                         snowUnlocked && snowHov ? 1 : 0, 720.0f, 250.0f, 1.8f, 1.8f, 0.0f,
                         snowUnlocked ? ColorRGBA::White() : ColorRGBA{0.6f, 0.6f, 0.6f, 1.0f},
                         -274.0f);
    if (!snowUnlocked) {
        sprites_->DrawSprite("spr_camp_port_lock", 0, 720.0f, 250.0f, 1.8f, 1.8f, 0.0f,
                             ColorRGBA::White(), -275.0f);
    }

    const char* lockBtns[2] = {
        "spr_camp_port_thundercity_btn",
        "spr_camp_port_wonderland_btn",
    };
    const float lockXs[2] = {1190.0f, 1500.0f};
    const float lockYs[2] = {580.0f, 310.0f};
    for (int i = 0; i < 2; ++i) {
        sprites_->DrawSprite(lockBtns[i], 0, lockXs[i], lockYs[i], 1.8f, 1.8f, 0.0f,
                             {0.6f, 0.6f, 0.6f, 1.0f}, -274.0f);
        sprites_->DrawSprite("spr_camp_port_lock", 0, lockXs[i], lockYs[i], 1.8f, 1.8f, 0.0f,
                             ColorRGBA::White(), -275.0f);
    }

    const bool clHov = SpriteBounds("spr_camp_port_close_btn", 1740.0f, 60.0f, 1.8f, 1.8f)
                           .Contains(lastInput_.mouseX, lastInput_.mouseY);
    sprites_->DrawSprite("spr_camp_port_close_btn", clHov ? 1 : 0, 1740.0f, 60.0f, 1.8f, 1.8f,
                         0.0f, ColorRGBA::White(), -278.0f);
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

    if (input.lastKeyCode == kKeyF3) {
        showPerfBadge_ = !showPerfBadge_;
        ShowToast(showPerfBadge_ ? "已开启性能监控徽标" : "已隐藏性能监控徽标", 100);
        if (audio_) audio_->PlaySfx("snd_button", 0.75f);
    }

    // Modal overlays consume input cleanly before underlying room
    if (townPanels_.IsOpen()) {
        townPanels_.Tick(input, appTick_);
        if (!townPanels_.IsOpen()) RefreshTaskTipMode();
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
            worldMapModalOpen_ = true;
            if (initialized_) PersistSave();
            return;
        }
        if (startBounds.Contains(input.mouseX, input.mouseY)) {
            if (audio_) audio_->PlaySfx("snd_button", 0.85f);
            EnterMap();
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
            if (audio_) audio_->PlaySfx("snd_button", 0.85f);
            if (initialized_) PersistSave();
            if (b.action == 0) {
                EnterTowerCake();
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
        EnterMap();
    }
}

void FvmGameApp::TickMap(const InputState& input) {
    if (TickPlayerHudButtons(input)) return;
    if (TryHandleTownBottomDockClick(input, 1710.0f, 1076.0f)) return;

    const Rect worldMapBounds = SpriteBounds("spr_world_map_button", 1670.0f, 80.0f, 0.9f, 0.9f);
    const Rect labBtn = SpriteBounds("spr_laboratory_icon", 600.0f, 20.0f, 0.9f, 0.9f);

    if (input.rightPressed || input.lastKeyCode == kKeyEsc) {
        if (audio_) audio_->PlaySfx("snd_button", 0.8f);
        EnterMenu();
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
        worldMapModalOpen_ = true;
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
                if (audio_) audio_->PlaySfx("snd_button", 0.88f);
                EnterTowerCake();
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
                campPortModalOpen_ = true;
                if (initialized_) PersistSave();
                return;
            }

            const bool unlocked = sandboxAll ||
                                  saveData_.playerLevel >= n.playerLevelRequire ||
                                  progression_.IsLevelNodeUnlocked(saveData_, currentMapId_, n.id, catalog_);
            if (!unlocked) {
                if (audio_) audio_->PlaySfx("snd_button", 0.65f);
                ShowToast("需要冒险家 Lv." + std::to_string(n.playerLevelRequire) + " 解锁", 140);
                return;
            }

            returnToTowerCake_ = false;
            if (audio_) audio_->PlaySfx("snd_button", 0.85f);
            EnterReadyRoom();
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
            returnToTowerCake_ = true;
            if (audio_) audio_->PlaySfx("snd_button", 0.90f);
            EnterReadyRoom();
        } else if (cancelR.Contains(input.mouseX, input.mouseY)) {
            towerConfirmOpen_ = false;
            if (audio_) audio_->PlaySfx("snd_button", 0.75f);
        }
        return;
    }

    if (input.rightPressed || input.lastKeyCode == kKeyEsc) {
        if (audio_) audio_->PlaySfx("snd_button", 0.8f);
        EnterMap();
        return;
    }

    if (std::abs(input.wheelDeltaY) > 0.1f) {
        towerPage_ = std::clamp(towerPage_ + (input.wheelDeltaY < 0.0f ? 1 : -1), 1, totalPages);
    }

    if (!input.leftPressed) return;

    // Close button at (1786, 68)
    if (Rect{1746.0f, 28.0f, 80.0f, 80.0f}.Contains(input.mouseX, input.mouseY)) {
        if (audio_) audio_->PlaySfx("snd_button", 0.8f);
        EnterMap();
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
        if (hardMode_) {
            towerConfirmOpen_ = true;
            return;
        }
        returnToTowerCake_ = true;
        EnterReadyRoom();
        return;
    }
}

void FvmGameApp::TickReady(const InputState& input) {
    prevReadyPoolScrollY_ = readyPoolScrollY_;
    // Advance flying card animations
    for (auto& fc : flyingCards_) {
        ++fc.age;
    }
    flyingCards_.erase(
        std::remove_if(flyingCards_.begin(), flyingCards_.end(),
                       [](const FlyingCardAnim& f) { return f.age >= f.duration; }),
        flyingCards_.end());

    // Advance start-battle button press animation
    if (battleStartAnimTicks_ > 0) {
        ++battleStartAnimTicks_;
        if (battleStartAnimTicks_ >= 12) {
            StartBattle(true);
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

    if (readyQuitConfirmOpen_) {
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
            if (audio_) audio_->PlaySfx("snd_button", 0.80f);
            if (returnToTowerCake_) EnterTowerCake();
            else EnterMap();
        } else if (cancelR.Contains(input.mouseX, input.mouseY)) {
            readyQuitConfirmOpen_ = false;
            if (audio_) audio_->PlaySfx("snd_button", 0.75f);
        }
        return;
    }

    // Right-click on a candidate pool card cycles its unlocked evolution shape;
    // right-click elsewhere returns to map / tower.
    if (input.rightPressed) {
        if (poolViewport.Contains(input.mouseX, input.mouseY)) {
            bool handled = false;
            for (size_t i = 0; i < availableCardPool_.size(); ++i) {
                const int col = static_cast<int>(i) % kReadyPoolCols;
                const int row = static_cast<int>(i) / kReadyPoolCols;
                const float px = kReadyPoolStartX + static_cast<float>(col) * kReadyPoolStepX;
                const float py = kReadyPoolStartY + static_cast<float>(row) * kReadyPoolStepY - readyPoolScrollY_;
                if (py < kReadyPoolClipTop || py > kReadyPoolClipBottom) continue;
                if (!Rect{px - 40.0f, py - 46.0f, 80.0f, 92.0f}.Contains(input.mouseX, input.mouseY)) continue;
                const std::string& cid = availableCardPool_[i];
                inspectedCardId_ = cid;
                int star = 3, shape = 0, maxShape = 0;
                QuerySavedCardStarShape(cid, star, shape, maxShape);
                handled = true;
                if (maxShape > 0) {
                    const int nextSh = (shape + 1) % (maxShape + 1);
                    if (progression_.EvolveCardShape(saveData_, cid, nextSh, catalog_)) {
                        PersistSave();
                        if (audio_) audio_->PlaySfx("snd_button", 0.85f);
                        if (const CardDef* cdef = catalog_.FindCard(cid)) {
                            ShowToast("已切换出战形态：" + cdef->GetShape(nextSh).name, 85);
                        }
                    }
                } else {
                    ShowToast("该卡片暂无已解锁的转职形态", 75);
                }
                break;
            }
            if (handled) return;
        }
        if (audio_) audio_->PlaySfx("snd_button", 0.75f);
        if (returnToTowerCake_) EnterTowerCake();
        else EnterMap();
        return;
    }

    if (input.lastKeyCode == kKeyEsc) {
        if (audio_) audio_->PlaySfx("snd_button", 0.75f);
        if (returnToTowerCake_) EnterTowerCake();
        else EnterMap();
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

    // Hover card inspection over visible pool & deck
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

    if (!input.leftPressed || suppressPoolTap) return;

    // Magnifying glass / Map Preview -> Enemy & BOSS Lineup Modal
    const Rect previewBtn = SpriteBounds("spr_ready_room_preview_btn", 735.0f, 455.0f, 1.0f, 1.0f);
    const Rect mapPreviewBox{136.0f, 95.0f, 634.0f, 398.0f};
    if (previewBtn.Contains(input.mouseX, input.mouseY) || mapPreviewBox.Contains(input.mouseX, input.mouseY)) {
        enemyPreviewModalOpen_ = true;
        readyPreviewPage_ = 0;
        if (audio_) audio_->PlaySfx("snd_button", 0.8f);
        return;
    }

    // Authentic Battle Start Button at (1680, 820) scale 1.8
    const Rect startBtn = SpriteBounds("spr_battlestart_button", 1680.0f, 820.0f, 1.8f, 1.8f);
    if (startBtn.Contains(input.mouseX, input.mouseY)) {
        if (selectedDeckIds_.empty()) {
            ShowToast("请至少选择 1 张防御卡再开始战斗！", 120);
            if (audio_) audio_->PlaySfx("snd_button", 0.7f);
        } else {
            battleStartAnimTicks_ = 1;
            if (audio_) audio_->PlaySfx("snd_button", 0.9f);
        }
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
        std::vector<std::string> loaded = progression_.LoadCustomDeckSlot(saveData_, p - 1);
        if (loaded.empty()) {
            std::vector<std::string> seed = selectedDeckIds_;
            if (seed.empty()) {
                selectedDeckIds_.clear();
                BuildDefaultDeckForLevel(activeLevelCfg_, 1);
                seed = selectedDeckIds_;
            }
            progression_.SaveCustomDeckSlot(saveData_, p - 1, seed, "卡组" + std::to_string(p));
            loaded = seed;
        }
        selectedDeckIds_ = loaded;
        deckFirstVisibleSlot_ = 0;
        flyingCards_.clear();
        if (!selectedDeckIds_.empty()) {
            inspectedCardId_ = selectedDeckIds_.front();
        }
        PersistSave();
        if (audio_) audio_->PlaySfx("snd_button", 0.80f);
        ShowToast("已加载自定义编队：" + std::to_string(p), 90);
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
            for (int vis = 0; vis < kReadyVisibleDeckCols; ++vis) {
                const int slotIdx = deckFirstVisibleSlot_ + vis;
                if (slotIdx >= static_cast<int>(selectedDeckIds_.size()) || slotIdx > 20) break;
                const std::string& cid = selectedDeckIds_[static_cast<size_t>(slotIdx)];
                auto pit = std::find(availableCardPool_.begin(), availableCardPool_.end(), cid);
                if (pit == availableCardPool_.end()) continue;
                const int idx = static_cast<int>(pit - availableCardPool_.begin());
                int star = 3, shape = 0, maxShape = 0;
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
            if (pit != availableCardPool_.end()) {
                const int idx = static_cast<int>(pit - availableCardPool_.begin());
                int star = 3, shape = 0, maxShape = 0;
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
            int star = 3, shape = 0, maxShape = 0;
            QuerySavedCardStarShape(cid, star, shape, maxShape);

            auto it = std::find(selectedDeckIds_.begin(), selectedDeckIds_.end(), cid);
            if (it != selectedDeckIds_.end()) {
                const int slotIdx = static_cast<int>(it - selectedDeckIds_.begin());
                selectedDeckIds_.erase(it);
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
        if (hasPlayerCard) {
            ShowToast("主角出战后不可撤回或铲除！", 110);
            if (audio_) audio_->PlaySfx("snd_button", 0.60f);
            holdingShovel_ = false;
            draggingAction_ = false;
            return true;
        }
        std::string targetCardId;
        int targetShape = 0;
        int targetStar = 0;
        if (const GridCell* cell = battle_.GetCell(col, row)) {
            for (int layer = 3; layer >= 0; --layer) {
                const EntityId cid = cell->cardLayers[layer];
                if (cid == kInvalidEntityId) continue;
                CardBase* c = battle_.FindCard(cid);
                if (c != nullptr && c->alive && c->canShovelRemove) {
                    targetCardId = c->cardId;
                    targetShape = c->shape;
                    targetStar = c->star;
                    break;
                }
            }
        }
        const std::string shovelSpr = progression_.GetShovelSpriteName(saveData_);
        if (battle_.ShovelCell(col, row)) {
            activeVfx_.push_back({shovelSpr, wp.x + 12.0f, wp.y - 24.0f, 1.35f, 0, 16});
            activeVfx_.push_back({isWaterCell ? "spr_enter_water_effect" : "spr_place_effect",
                                  wp.x, wp.y + (isWaterCell ? 18.0f : 12.0f), 1.8f, 0, 14});
            if (audio_) audio_->PlaySfx(isWaterCell ? "snd_enter_water" : "snd_shovel", 0.85f);
            if (!targetCardId.empty()) {
                if (const CardDef* def = catalog_.FindCard(targetCardId)) {
                    const int starIdx = std::clamp(targetStar, 0, kMaxCardStars - 1);
                    const int shapeIdx = std::clamp(targetShape, 0, ProgressionSystem::kMaxCardShapeIndex);
                    const int baseCost = def->GetShape(shapeIdx).cost[static_cast<size_t>(starIdx)];
                    const float ratio = progression_.GetShovelFlameRecoveryRatio(saveData_);
                    const int refund = static_cast<int>(
                        std::floor(static_cast<double>(baseCost) * static_cast<double>(ratio)));
                    if (refund > 0) {
                        battle_.AddFlame(refund);
                        char buf[32];
                        std::snprintf(buf, sizeof(buf), "+%d", refund);
                        floatingLabels_.push_back({buf, wp.x, wp.y - 44.0f, 0xFFFFEA75u, 0, 36});
                        flamePopTicks_ = 14;
                    }
                }
            }
        }
        holdingShovel_ = false;
        draggingAction_ = false;
        return true;
    }

    const auto& slots = battle_.GetSlots();
    if (heldSlotIdx_ >= 0 && heldSlotIdx_ < static_cast<int>(slots.size())) {
        const EntityId placed = battle_.PlaceCardFromSlot(static_cast<size_t>(heldSlotIdx_), col, row);
        if (placed != kInvalidEntityId) {
            activeVfx_.push_back({isWaterCell ? "spr_enter_water_effect" : "spr_place_effect",
                                  wp.x, wp.y + (isWaterCell ? 18.0f : 12.0f), 1.8f, 0, 14});
            if (audio_) audio_->PlaySfx(isWaterCell ? "snd_enter_water" : "snd_place1", 0.85f);
            heldSlotIdx_ = -1;
            draggingAction_ = false;
            return true;
        }
    }
    return false;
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
        auto it = flameAgeFrames_.find(fl.id);
        if (it == flameAgeFrames_.end()) {
            flameAgeFrames_.emplace(fl.id, 0);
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
    if (isCustomLabBattle_) {
        EnterMenu();
        townPanels_.Open(TownPanelKind::Laboratory);
    } else if (returnToTowerCake_) {
        EnterTowerCake();
    } else {
        EnterMap();
    }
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
            flyingFlames_.push_back({pf.x, pf.y, pf.val, 0, 20});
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
                ExitBattleToOrigin();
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
                if (audio_) audio_->PlaySfx("snd_button", 0.85f);
                if (mode == 1) {
                    pauseMenuOpen_ = false;
                    awaitingInitialPlayerPlacement_ = false;
                    ExitBattleToOrigin();
                } else {
                    pauseMenuOpen_ = false;
                    StartBattle(true);
                }
            } else if (cancelR.Contains(input.mouseX, input.mouseY)) {
                pauseConfirmMode_ = 0;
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

    const Rect speedTextR{0.0f, 18.0f, 300.0f, 36.0f};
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

    // 4. Keyboard shortcuts (PC / 2in1)
    const auto& slots = battle_.GetSlots();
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
    } else if (input.lastKeyCode == kKeyQ) {
        holdingShovel_ = !holdingShovel_;
        heldSlotIdx_ = -1;
        draggingAction_ = false;
    } else if ((input.lastKeyCode >= kKey1 && input.lastKeyCode <= kKey9) || input.lastKeyCode == kKey0) {
        const int idx = (input.lastKeyCode == kKey0) ? 9 : (input.lastKeyCode - kKey1);
        if (idx >= 0 && idx < static_cast<int>(slots.size())) {
            const int cost = battle_.GetEffectiveSlotCost(static_cast<size_t>(idx));
            if (heldSlotIdx_ == idx && !draggingAction_) {
                heldSlotIdx_ = -1;
            } else if (slots[static_cast<size_t>(idx)].cooldownRemaining <= 0 && battle_.GetFlame() >= cost) {
                heldSlotIdx_ = idx;
                holdingShovel_ = false;
                draggingAction_ = false;
            } else if (battle_.GetFlame() < cost) {
                flameWarningTicks_ = 28;
            }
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
                if (holdingShovel_ && !draggingAction_) {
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
                const Rect slotR{cx - 45.0f, cy - 59.0f, 90.0f, 118.0f};
                if (!slotR.Contains(input.mouseX, input.mouseY)) continue;
                const int cost = battle_.GetEffectiveSlotCost(i);
                if (heldSlotIdx_ == static_cast<int>(i) && !draggingAction_) {
                    heldSlotIdx_ = -1;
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
                        ShowToast("当前位置无法放置该卡片（水路请先放木盘子）", 95);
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
                ShowToast("当前位置无法放置该卡片（水路请先放木盘子）", 95);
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
        const InputState emptyInput{};
        for (int s = 0; s < speedMultiplier_; ++s) {
            battle_.Step();
            mapHazards_.Step(battle_);
            playerSys_.Step(battle_, s == 0 ? input : emptyInput);
            if (battle_.GetOutcome() != BattleOutcome::InProgress) break;
        }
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

    // 7. Drain battle SFX & VFX events
    std::vector<SfxEvent> sfxBatch;
    std::vector<VfxEvent> vfxBatch;
    BattleEventBus::Instance().Drain(sfxBatch, vfxBatch);
    if (audio_) {
        for (const auto& s : sfxBatch) {
            audio_->PlaySfx(s.soundName, s.volume, 40);
        }
    }
    for (const auto& v : vfxBatch) {
        activeVfx_.push_back({v.spriteName, v.x, v.y, v.scale, 0, v.durationFrames});
    }
    for (auto& v : activeVfx_) ++v.age;
    activeVfx_.erase(
        std::remove_if(activeVfx_.begin(), activeVfx_.end(),
                       [](const ActiveVfx& v) { return v.age >= v.duration; }),
        activeVfx_.end());

    UpdateFlameAutoCollect(input);
    UpdateBattleMusic();
    HandleBattleSettlementIfNeeded();
}

void FvmGameApp::UpdateBattleMusic() {
    if (!audio_) return;
    const int wave = battle_.GetCurrentWave();
    int phase = 1;
    if (wave >= activeLevelCfg_.bossWave && !activeBattleNode_.bossMusic.empty()) phase = 3;
    else if (wave >= activeLevelCfg_.eliteWave && !activeBattleNode_.eliteMusic.empty()) phase = 2;

    if (phase != lastMusicPhase_) {
        lastMusicPhase_ = phase;
        std::string track = (phase == 3) ? activeBattleNode_.bossMusic
                          : (phase == 2) ? activeBattleNode_.eliteMusic
                                         : activeBattleNode_.preMusic;
        if (track.empty()) track = "mus_delicious_island_daytime_pre";
        audio_->PlayBgm(track, 0.55f, true);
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
        lastVictoryFirstClear_ = firstClear;
        const int clearSec = static_cast<int>(battle_.GetBattleTick() / 60u);

        progression_.RecordBattleChallengeStats(
            saveData_, lid, battle_.GetFlame(),
            battle_.GetCatLossCount(),
            battle_.GetCardLossCount(),
            clearSec,
            playerSys_.HasUsedWeaponsOrGems());
        lastVictorySummary_ = progression_.ApplyLevelVictoryRewards(saveData_, mapKey, lid, firstClear);
        if (hardMode_) {
            saveData_.clearedLevels[lid + "_hard"] += 1;
            saveData_.gold += 200;
            lastVictorySummary_.goldGranted += 200;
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
        room_ != RoomId::Ready) {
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
    int hotkeyNumber,
    int overrideCost
) {
    if (!renderer_) return;
    const CardDef* def = inBattle ? battle_.FindCardDef(cardId) : nullptr;
    if (!def) def = catalog_.FindCard(cardId);
    const int baseCost = def ? def->GetShape(shape).cost[static_cast<size_t>(std::clamp(star, 0, 16))] : 0;
    const int cost = (overrideCost >= 0) ? overrideCost : baseCost;

    const float hoverMul = (hovered && !dimmed && !selected) ? 1.045f : 1.0f;
    const float effScale = slotScale * hoverMul;
    const float r = effScale / 0.33f;
    const float drawCy = selected ? (cy - 6.0f * r) : cy;
    const float cardW = 271.0f * effScale;
    const float cardH = 358.0f * effScale;

    if (selected) {
        DrawRoundedPanel({cx - cardW * 0.5f - 4.0f, drawCy - cardH * 0.5f - 4.0f, cardW + 8.0f, cardH + 8.0f},
                         0xFFD952F0u, 11.0f * r, depth + 1.0f);
    }

    const ColorRGBA baseTint = dimmed ? ColorRGBA{0.54f, 0.54f, 0.58f, 1.0f} : ColorRGBA::White();
    const std::string slotSpr = CardSlotFrameSprite(cardId);

    // 1. Authentic Card Frame (blue / shop-purple / magic_chicken-black)
    if (sprites_) {
        sprites_->DrawSprite(slotSpr, 0, cx, drawCy, effScale, effScale, 0.0f, baseTint, depth);
    } else {
        DrawRoundedPanel({cx - cardW * 0.5f, drawCy - cardH * 0.5f, cardW, cardH}, 0x7FC8E8FFu, 8.0f, depth);
    }

    // 2. Optically Centered & Auto-Fitted Food Icon
    const std::string foodSpr = CardSpriteName(cardId, shape);
    if (sprites_) {
        const SpriteMeta* sm = sprites_->FindSprite(foodSpr);
        const int animFrame = (hovered || selected) ? static_cast<int>((appTick_ / 5u) % 24u) : 0;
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
        const uint32_t priceColor = dimmed ? 0xFF332820u : (okCost ? 0xFF1F1208u : 0xFFD11919u);
        text_->DrawTextStyled(costBuf, cx + 6.0f * r, drawCy + 43.5f * r,
                              std::max(14.0, 20.5 * static_cast<double>(r)),
                              priceColor, 68.0 * r, TextStyleSpec::CardCost(okCost),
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

        if (hotkeyNumber >= 0 && sprites_ && text_) {
            sprites_->DrawSprite("spr_hotkey_prompt", 0, cx + 32.0f * r, drawCy - 46.0f * r,
                                 0.92f * r, 0.92f * r, 0.0f, ColorRGBA::White(), depth - 5.0f);
            char hk[8];
            std::snprintf(hk, sizeof(hk), "%d", hotkeyNumber);
            text_->DrawTextStyled(hk, cx + 32.0f * r, drawCy - 46.0f * r, 14.0 * r,
                                  0xFF221408u, 28.0, TextStyleSpec::InkOnLight(true),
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

    if (roomFadeTicks_ > 0) {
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

        const bool isSpecialFacility = (n.id == "tower_cake" || n.id == "camp_shop" || n.id == "camp_port");
        const bool unlocked = isSpecialFacility || sandboxAll ||
                              saveData_.playerLevel >= n.playerLevelRequire ||
                              progression_.IsLevelNodeUnlocked(saveData_, currentMapId_, n.id, catalog_);

        const bool selected = (static_cast<int>(i) == selectedNodeIdx_);
        const bool cleared = !isSpecialFacility &&
            (saveData_.clearedLevels.count(hardMode_ ? (n.id + "_hard") : n.id) > 0 ||
             (!hardMode_ && saveData_.clearedLevels.count(n.id) > 0));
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
        const bool cleared = (saveData_.clearedLevels.count(hardMode_ ? (node.id + "_hard") : node.id) > 0 ||
                              (!hardMode_ && saveData_.clearedLevels.count(node.id) > 0));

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
                DrawCardWidget(rw.cardId, rw.targetShape, 5,
                               1448.0f + static_cast<float>(r) * 124.0f, 260.0f,
                               0.28f, -18.0f, false, false, true);
            }
        }

        // Center Showcase of Standing Floor Enemies & BOSSes
        const int animF = static_cast<int>((appTick_ / 5u) % 24u);
        for (size_t e = 0; e < towerPreviewEnemies_.size() && e < 8; ++e) {
            const EnemyDef* ed = catalog_.FindEnemy(towerPreviewEnemies_[e]);
            if (!ed || !sprites_) continue;
            const bool isBoss = (catalog_.FindBoss(ed->id) != nullptr);
            const float ex = 640.0f + static_cast<float>(e % 4) * 180.0f;
            const float ey = 576.0f + static_cast<float>(e / 4) * 158.0f;
            const float sc = isBoss ? 0.68f : 1.05f;
            sprites_->DrawSprite(ed->spriteName, animF, ex, ey, sc, sc, 0.0f, ColorRGBA::White(), -16.0f);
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
                          !readyQuitConfirmOpen_ && !islandNoticeOpen_;

    // 1. Header: Level name on golden title plaque (498, 39); no custom back button/debug text.
    if (text_) {
        text_->DrawTextStyled(activeBattleNode_.name, 498.0f, 39.0f, 25.5, 0xFF5C4210u,
                              340.0, TextStyleSpec::InkOnLight(true), -10.0f, true, true);
    }

    // 2. Left-Upper Map & Standing Enemy Preview
    if (sprites_ && !activeLevelCfg_.mapSprite.empty()) {
        sprites_->DrawSpriteStretched(activeLevelCfg_.mapSprite, 0,
                                      136.0f, 95.0f, 634.0f, 398.0f,
                                      ColorRGBA::White(), 10.0f,
                                      ShaderMode::ClipRRect, 136.0f, 95.0f, 634.0f, 398.0f, 18.0f);

        const int idleFrame = static_cast<int>((appTick_ / 6u) % 24u);
        size_t shown = 0;
        for (const auto& bid : levelBossIds_) {
            if (shown >= 6) break;
            if (const EnemyDef* ed = catalog_.FindEnemy(bid)) {
                const float px = 575.0f + static_cast<float>(shown % 2) * 86.0f;
                const float py = 215.0f + static_cast<float>(shown / 2) * 95.0f;
                sprites_->DrawSprite(ed->spriteName, idleFrame, px, py, 0.68f, 0.68f, 0.0f,
                                     ColorRGBA::White(), 5.0f);
                ++shown;
            }
        }
        for (const auto& eid : levelEnemyIds_) {
            if (shown >= 6) break;
            if (const EnemyDef* ed = catalog_.FindEnemy(eid)) {
                const float px = 545.0f + static_cast<float>(shown % 3) * 66.0f;
                const float py = 215.0f + static_cast<float>(shown / 3) * 108.0f;
                sprites_->DrawSprite(ed->spriteName, idleFrame, px, py, 0.85f, 0.85f, 0.0f,
                                     ColorRGBA::White(), 6.0f);
                ++shown;
            }
        }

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
        std::snprintf(line2, sizeof(line2), "战场网格：%d × %d", activeLevelCfg_.mapCols, activeLevelCfg_.mapRows);
        const char* tfName = (activeLevelCfg_.timeFeature == LevelTimeFeature::Sandstorm) ? "沙漠风暴（防沙/风扇克制）"
                           : (activeLevelCfg_.timeFeature == LevelTimeFeature::Fog)       ? "黑夜浓雾（油灯照亮/风扇驱散）"
                           : (activeLevelCfg_.timeFeature == LevelTimeFeature::Night)     ? "黑夜（无自然天降火苗）"
                                                                                          : "白天（定期天降火苗）";
        std::snprintf(line3, sizeof(line3), "环境：%s", tfName);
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
                    sprites_->DrawSprite(gd->icon, 0, gx, wy, 0.82f, 0.82f, 0.0f, ColorRGBA::White(), 3.0f);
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
            int star = 3, shape = 0, maxShape = 0;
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
                int star = 3, shape = 0, maxShape = 0;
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
                    int rewardTier = 1;
                    const std::string tierMap = returnToTowerCake_ ? "tower_cake" : currentMapId_;
                    if (tierMap == "tower_cake" || tierMap == "volcanic_island") rewardTier = 2;
                    else if (tierMap == "explore_camp" || tierMap == "undersea_vortex") rewardTier = 3;
                    else if (tierMap == "floating_island" || tierMap == "volcanic_ruins") rewardTier = 4;
                    else if (tierMap == "desert_trip") rewardTier = 5;
                    else if (tierMap == "thunder_snowy") rewardTier = 6;
                    drawRewardLine("经验（" + std::to_string((firstClear ? 220 : 90) * rewardTier) + "）");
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
                int star = 3, shape = 0, maxShape = 0;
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

        const int animF = static_cast<int>((appTick_ / 5u) % 24u);
        if (sprites_) {
            for (int i = 0; i < count; ++i) {
                const std::string& eid = levelEnemyIds_[static_cast<size_t>(startIdx + i)];
                const EnemyDef* ed = catalog_.FindEnemy(eid);
                if (!ed) continue;
                const float ex = 300.0f + static_cast<float>(i % 10) * 170.0f;
                const float ey = 300.0f + static_cast<float>(i / 10) * 230.0f;
                sprites_->DrawSprite(ed->spriteName, animF, ex, ey, 0.95f, 0.95f, 0.0f,
                                     ColorRGBA::White(), -212.0f);
            }
            for (size_t i = 0; i < levelBossIds_.size() && i < 10; ++i) {
                const EnemyDef* ed = catalog_.FindEnemy(levelBossIds_[i]);
                if (!ed) continue;
                const float bx = 300.0f + static_cast<float>(i % 5) * 340.0f;
                const float by = bossRowY + static_cast<float>(i / 5) * 280.0f;
                sprites_->DrawSprite(ed->spriteName, animF, bx, by, 1.0f, 1.0f, 0.0f,
                                     ColorRGBA::White(), -212.0f);
            }
            const bool closeHov = SpriteBounds("spr_closemenu_btn", 1830.0f, 64.0f, 1.4f, 1.4f)
                                      .Contains(lastInput_.mouseX, lastInput_.mouseY);
            sprites_->DrawSprite("spr_closemenu_btn", closeHov ? 1 : 0, 1830.0f, 64.0f,
                                 1.4f, 1.4f, 0.0f, ColorRGBA::White(), -214.0f);
        }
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
        sprites_->DrawSprite(activeLevelCfg_.mapSprite, 0, 0.0f, 0.0f, 1.0f, 1.0f, 0.0f,
                             ColorRGBA::White(), 500.0f);
    }

    // 1b. Level time-limit countdown (MM:SS, urgent <= 30s)
    const int remainingFrames = battle_.GetRemainingTimeFrames();
    if (remainingFrames >= 0 && sprites_) {
        const int totalSecs = remainingFrames / 60;
        const int mins = totalSecs / 60;
        const int secs = totalSecs % 60;
        const bool urgent = remainingFrames <= 30 * 60;
        const std::string timerSpr = urgent ? "spr_timer_number_urgent" : "spr_timer_number";
        const float tcx = kLogicalWidth * 0.5f;
        const float tcy = 170.0f;
        const ColorRGBA timerTint = urgent ? ColorRGBA{1.0f, 0.82f, 0.78f, 1.0f} : ColorRGBA::White();
        sprites_->DrawSprite(timerSpr, (mins / 10) % 10, tcx - 108.0f, tcy, 1.65f, 1.65f, 0.0f,
                             timerTint, -216.0f);
        sprites_->DrawSprite(timerSpr, mins % 10, tcx - 62.0f, tcy, 1.65f, 1.65f, 0.0f,
                             timerTint, -216.0f);
        sprites_->DrawSprite("spr_timer_split", urgent ? 1 : 0, tcx, tcy, 1.65f, 1.65f, 0.0f,
                             timerTint, -216.0f);
        sprites_->DrawSprite(timerSpr, secs / 10, tcx + 62.0f, tcy, 1.65f, 1.65f, 0.0f,
                             timerTint, -216.0f);
        sprites_->DrawSprite(timerSpr, secs % 10, tcx + 108.0f, tcy, 1.65f, 1.65f, 0.0f,
                             timerTint, -216.0f);
    }

    // 2. Dynamic Row Guards from BattleWorld
    if (sprites_) {
        for (const RowGuard& g : battle_.GetRowGuards()) {
            if (!g.alive) continue;
            const int animCount = (g.state == RowGuardState::Idle) ? (g.isCrab ? 8 : 10)
                                 : (g.state == RowGuardState::Awake) ? (g.isCrab ? 6 : 4)
                                                                     : (g.isCrab ? 9 : 8);
            int frame = static_cast<int>((g.timer / 6) % std::max(1, animCount));
            if (const SpriteMeta* sm = sprites_->FindSprite(g.spriteName)) {
                if (!sm->frames.empty()) {
                    frame = std::clamp(frame, 0, static_cast<int>(sm->frames.size()) - 1);
                }
            }
            const float guardScaleX = 1.75f * (g.dirX < 0.0f ? -1.0f : 1.0f);
            float gx = g.x;
            float gy = g.y;
            auto git = prevGuardPos_.find(g.row);
            if (git != prevGuardPos_.end()) {
                interpPoint(git->second.first, git->second.second, g.x, g.y, gx, gy);
            }
            sprites_->DrawSprite(g.spriteName, frame, gx, gy + 26.0f, guardScaleX, 1.75f, 0.0f,
                                 ColorRGBA::White(), 205.0f - static_cast<float>(g.row) * 20.0f);
        }
    }

    // 3. Chapter Environmental Hazards & Weather
    mapHazards_.Render(renderer_, sprites_, appTick_, renderAlpha);

    // 4. Pure placement ghost preview (obj_card_preview style: no cross-guide bands or colored cells)
    const GridCoord hoverGc = battle_.WorldToGrid(lastInput_.mouseX, lastInput_.mouseY + 35.0f);
    EntityId shovelHighlightCardId = kInvalidEntityId;
    const auto& slots = battle_.GetSlots();
    if (hoverGc.valid && holdingShovel_) {
        if (const GridCell* cell = battle_.GetCell(hoverGc.col, hoverGc.row)) {
            int bestPriority = -1;
            for (int layer = 3; layer >= 0; --layer) {
                const EntityId id = cell->cardLayers[layer];
                if (id == kInvalidEntityId) continue;
                CardBase* c = battle_.FindCard(id);
                if (!c || !c->alive) continue;
                const int prio = 3 - layer;
                if (prio > bestPriority) {
                    bestPriority = prio;
                    shovelHighlightCardId = id;
                }
            }
        }
    } else if (hoverGc.valid && heldSlotIdx_ >= 0 && heldSlotIdx_ < static_cast<int>(slots.size())) {
        const auto& heldSlot = slots[static_cast<size_t>(heldSlotIdx_)];
        const bool valid = battle_.CanPlaceCard(heldSlot.cardId, hoverGc.col, hoverGc.row);
        if (valid && sprites_) {
            const WorldPos wp = battle_.GridToWorld(hoverGc.col, hoverGc.row);
            sprites_->DrawSprite(CardSpriteName(heldSlot.cardId, heldSlot.shape), 0, wp.x, wp.y + 22.0f,
                                 1.8f, 1.8f, 0.0f, ColorRGBA{1.0f, 1.0f, 1.0f, 0.5f}, 255.0f);
        }
    }

    // 5. Render planted cards
    for (const auto& up : battle_.GetCards()) {
        const CardBase* c = up.get();
        if (!c || !c->alive) continue;
        const float layerOffset = (c->layer == CardLayer::Base) ? 12.0f
                                : (c->layer == CardLayer::Overlay) ? -6.0f : 0.0f;
        const float depth = 200.0f - static_cast<float>(c->gridRow) * 20.0f + layerOffset;
        const int animFrame = static_cast<int>((battle_.GetBattleTick() / 5u) % 24u);

        ColorRGBA tint = c->isSlowdown ? ColorRGBA{0.65f, 0.85f, 1.0f, 1.0f} : ColorRGBA::White();
        if (c->id == shovelHighlightCardId) {
            tint = ColorRGBA{1.0f, 0.52f, 0.48f, 1.0f};
        }

        ShaderMode sh = ShaderMode::Normal;
        float p0 = 0.0f, p1 = 0.0f, p2 = 0.0f, p3 = 0.0f;
        if (c->flashValue > 0.0f) {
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
        const float drawX = c->x;
        const float drawY = c->y + footOffset;
        bool drew = false;
        if (sprites_) {
            if (c->isMedusaStatue) {
                drew = sprites_->DrawSprite("spr_medusa_statue", 0, drawX, drawY, 1.8f, 1.8f, 0.0f,
                                            tint, depth, sh, p0, p1, p2, p3);
            } else {
                drew = sprites_->DrawSprite(spr, animFrame, drawX, drawY, 1.8f, 1.8f, 0.0f,
                                            tint, depth, sh, p0, p1, p2, p3);
            }
        }
        if (!drew) {
            SpriteDrawCmd fb{};
            fb.x = c->x; fb.y = c->y; fb.w = 72.0f; fb.h = 72.0f;
            fb.originX = 0.5f; fb.originY = 0.5f;
            fb.color = ColorRGBA::FromU32(0xF5B041FFu);
            fb.color.a = cardAlpha;
            fb.depth = depth;
            renderer_->Submit(fb);
        }
        if (c->isFrozen && !c->isMedusaStatue && sprites_) {
            sprites_->DrawSprite("spr_mouse_frozen", 0, drawX, drawY + 95.0f, 1.8f, 1.8f, 0.0f,
                                 ColorRGBA{1.0f, 1.0f, 1.0f, cardAlpha}, depth - 1.0f);
        }
        if (c->state == CardState::Sleep && !c->isMedusaStatue && sprites_) {
            const int sleepFrame = static_cast<int>((battle_.GetBattleTick() / 8u) % 6u);
            sprites_->DrawSprite("spr_card_sleep", sleepFrame, drawX, drawY - 8.0f,
                                 1.8f, 1.8f, 0.0f,
                                 ColorRGBA{1.0f, 1.0f, 1.0f, cardAlpha}, depth - 1.0f);
        }

        if (c->hp < c->maxHp && c->maxHp >= 450.0f) {
            const float bw = 58.0f;
            const float ratio = std::clamp(c->hp / std::max(1.0f, c->maxHp), 0.0f, 1.0f);
            DrawRoundedPanel({c->x - bw * 0.5f, c->y - 44.0f, bw, 7.0f}, 0x000000B0u, 3.0f, depth - 2.0f);
            DrawRoundedPanel({c->x - bw * 0.5f + 1.0f, c->y - 43.0f, (bw - 2.0f) * ratio, 5.0f},
                             0x5CE65CFFu, 2.5f, depth - 3.0f);
        }
    }

    // 6. Render enemies & BOSSes
    const EnemyBase* activeBoss = nullptr;
    int activeBossCount = 0;
    for (const auto& up : battle_.GetEnemies()) {
        const EnemyBase* e = up.get();
        if (!e || !e->alive) continue;
        if (e->isBoss) {
            activeBoss = e;
            ++activeBossCount;
        }

        const float depth = 195.0f - static_cast<float>(e->gridRow) * 20.0f - (e->isBoss ? 5.0f : 0.0f);
        const int animFrame = static_cast<int>((battle_.GetBattleTick() / 5u) % 32u);
        ColorRGBA tint = e->isFrozen ? ColorRGBA{0.45f, 0.80f, 1.0f, 1.0f}
                       : e->isSlowdown ? ColorRGBA{0.68f, 0.88f, 1.0f, 1.0f}
                                       : ColorRGBA::White();
        ShaderMode sh = ShaderMode::Normal;
        float p0 = 0.0f, p1 = 0.0f, p2 = 0.0f, p3 = 0.0f;
        if (e->flashValue > 0.0f) {
            sh = ShaderMode::HitEffect;
            p0 = 1.0f - std::clamp(e->flashValue / 200.0f, 0.0f, 1.0f);
            p1 = p2 = p3 = 0.9f;
        }

        const float enemyAlpha = std::clamp(e->drawAlpha, 0.0f, 1.0f);
        tint.a = std::clamp(tint.a * enemyAlpha, 0.0f, 1.0f);
        const float scaleY = e->isBoss ? 1.5f : 1.8f;
        const float signedScale = (e->drawScaleX < 0.0f) ? std::min(-0.01f, e->drawScaleX)
                                                         : std::max(0.01f, e->drawScaleX);
        const float scaleX = scaleY * signedScale;
        float enemyDrawX = e->x;
        float enemyDrawY = e->y;
        auto eit = prevEnemyPos_.find(e->id);
        if (eit != prevEnemyPos_.end()) {
            interpPoint(eit->second.first, eit->second.second, e->x, e->y, enemyDrawX, enemyDrawY);
        }
        bool drew = sprites_ && !e->spriteName.empty() &&
                    sprites_->DrawSprite(e->spriteName, animFrame, enemyDrawX, enemyDrawY + 34.0f,
                                         scaleX, scaleY, 0.0f, tint, depth, sh, p0, p1, p2, p3);
        if (!drew) {
            SpriteDrawCmd fb{};
            fb.x = enemyDrawX; fb.y = enemyDrawY;
            fb.w = (e->isBoss ? 130.0f : 74.0f) * std::fabs(signedScale);
            fb.h = e->isBoss ? 150.0f : 88.0f;
            fb.originX = 0.5f; fb.originY = 0.5f;
            fb.color = e->isBoss ? ColorRGBA::FromU32(0xC0392BFFu) : ColorRGBA::FromU32(0x8E8E93FFu);
            fb.color.a = enemyAlpha;
            fb.depth = depth;
            renderer_->Submit(fb);
        }

        if (!e->isBoss && (e->hp < e->maxHp || e->shieldHp > 0.0f)) {
            const float bw = 62.0f;
            const float bx = enemyDrawX - bw * 0.5f;
            const float by = enemyDrawY - 54.0f;
            DrawRoundedPanel({bx, by, bw, 8.0f}, 0x0E0E0ECCu, 4.0f, depth - 2.0f);
            const float ratio = std::clamp(e->hp / std::max(1.0f, e->maxHp), 0.0f, 1.0f);
            DrawRoundedPanel({bx + 1.0f, by + 1.0f, (bw - 2.0f) * ratio, 6.0f},
                             e->shieldHp > 0.0f ? 0x4FC3FFFFu : 0xF04438FFu, 3.0f, depth - 3.0f);
        }
    }

    // 7. Render bullets
    for (const auto& up : battle_.GetBullets()) {
        const BulletBase* b = up.get();
        if (!b || !b->alive) continue;
        const float depth = 185.0f - static_cast<float>(b->row) * 20.0f;
        const int animFrame = static_cast<int>((battle_.GetBattleTick() / 3u) % 8u);
        float bulletDrawX = b->x;
        float bulletDrawY = b->y;
        auto bit = prevBulletPos_.find(b->id);
        if (bit != prevBulletPos_.end()) {
            interpPoint(bit->second.first, bit->second.second, b->x, b->y,
                        bulletDrawX, bulletDrawY);
        }
        bool drew = sprites_ && !b->spriteName.empty() &&
                    sprites_->DrawSprite(b->spriteName, animFrame, bulletDrawX, bulletDrawY,
                                         1.8f, 1.8f, 0.0f, ColorRGBA::White(), depth);
        if (!drew) {
            SpriteDrawCmd fb{};
            fb.x = bulletDrawX; fb.y = bulletDrawY; fb.w = 24.0f; fb.h = 24.0f;
            fb.originX = 0.5f; fb.originY = 0.5f;
            fb.color = ColorRGBA::FromU32(0xFFE066FFu);
            fb.depth = depth;
            renderer_->Submit(fb);
        }
    }

    // 8. Collectible flames + flying orbs + transient VFX + floating labels
    for (const auto& fl : battle_.GetFlames()) {
        if (fl.collected) continue;
        const int animFrame = static_cast<int>((appTick_ / 4u) % 12u);
        const float bob = std::sin(static_cast<float>(appTick_ + fl.id * 17u) * 0.10f) * 4.0f;
        const float s = (fl.value < 20) ? 1.25f : 1.72f;
        float flameDrawX = fl.x;
        float flameDrawY = fl.y;
        auto fit = prevFlamePos_.find(fl.id);
        if (fit != prevFlamePos_.end()) {
            interpPoint(fit->second.first, fit->second.second, fl.x, fl.y,
                        flameDrawX, flameDrawY);
        }
        if (!sprites_ || !sprites_->DrawSprite("spr_flame", animFrame, flameDrawX, flameDrawY + bob,
                                               s, s, 0.0f, ColorRGBA::White(), -50.0f)) {
            DrawRoundedPanel({flameDrawX - 24.0f, flameDrawY - 24.0f, 48.0f, 48.0f},
                             0xFF9F1CFFu, 24.0f, -50.0f);
        }
    }
    for (const auto& ff : flyingFlames_) {
        if (!sprites_) continue;
        const float visualAge = std::max(0.0f, static_cast<float>(ff.age) + (renderAlpha - 1.0f));
        const float t = EaseInQuad(visualAge / static_cast<float>(std::max(1, ff.duration)));
        const float fx = ff.startX + (425.0f - ff.startX) * t;
        const float fy = ff.startY + (82.0f - ff.startY) * t - std::sin(t * 3.1415926f) * 42.0f;
        const float sc = 1.65f * (1.0f - 0.35f * t);
        sprites_->DrawSprite("spr_flame", static_cast<int>((appTick_ / 3u) % 12u), fx, fy,
                             sc, sc, 0.0f, {1.0f, 1.0f, 1.0f, 1.0f - 0.25f * t}, -235.0f);
    }
    for (const auto& v : activeVfx_) {
        if (!sprites_) continue;
        const SpriteMeta* sm = sprites_->FindSprite(v.spriteName);
        int frame = 0;
        if (sm && !sm->frames.empty()) {
            frame = (v.age * static_cast<int>(sm->frames.size())) / std::max(1, v.duration);
        }
        sprites_->DrawSprite(v.spriteName, frame, v.x, v.y, v.scale, v.scale, 0.0f,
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
        const float shakeX = (flameWarningTicks_ > 0)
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
        const bool affordable = (battle_.GetFlame() >= cost);
        const bool selected = (static_cast<int>(i) == heldSlotIdx_);
        const bool hov = Rect{cx - 44.0f, cy - 58.0f, 88.0f, 116.0f}
                             .Contains(lastInput_.mouseX, lastInput_.mouseY);
        const int hk = (showHotkeys && i < 10) ? static_cast<int>((i + 1) % 10) : -1;

        if (i < slotReadyFlashTicks_.size() && slotReadyFlashTicks_[i] > 0) {
            DrawRoundedPanel({cx - 46.0f, cy - 61.0f, 92.0f, 122.0f},
                             0xFFF275B0u, 12.0f, -208.0f);
        }

        DrawCardWidget(slots[i].cardId, slots[i].shape, slots[i].star,
                       cx, cy, 0.33f, -212.0f,
                       false, selected, hov, true, affordable,
                       slots[i].cooldownRemaining, slots[i].maxCooldown, hk, cost);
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

    // Minimal original-style speed text (top-left) and small Menu button (top-right).
    if (text_) {
        const char* spdText = (speedMultiplier_ >= 2) ? "加速:开（shift）" : "加速:关（shift）";
        text_->DrawTextStyled(spdText, 12.0f, 25.0f, 20.0, 0xFFFFFFFFu, 280.0,
                              TextStyleSpec::Button(false), -220.0f);
    }
    {
        const Rect menuR = SpriteBounds("spr_common_button", 1810.0f, 44.0f, 0.55f, 0.55f);
        const bool menuHov = menuR.Contains(lastInput_.mouseX, lastInput_.mouseY);
        DrawCommonButton(1810.0f, 44.0f, 0.55f, "菜单", menuHov, false, -220.0f, 16.0);
    }

    if (battle_.IsPaused() && !pauseMenuOpen_ && !awaitingInitialPlayerPlacement_ &&
        battle_.GetOutcome() == BattleOutcome::InProgress && text_) {
        text_->DrawTextStyled("暂停中", 960.0f, 540.0f, 30.0, 0xFFFFFFFFu, 220.0,
                              TextStyleSpec::Title(true), -225.0f, true, true);
    }

    // ==================== 10. Bottom-Right Wave Progress Bar ====================
    if (sprites_) {
        const float px = 1835.0f;
        const float py = 1048.0f;
        const int curW = battle_.GetCurrentWave();
        const int totW = std::max(1, battle_.GetTotalWaves());
        const float prog = std::clamp(static_cast<float>(curW) / static_cast<float>(totW), 0.0f, 1.0f);

        sprites_->DrawSprite("spr_level_progress_bg_right", 0, px, py, 1.8f, 1.8f, 0.0f, ColorRGBA::White(), -210.0f);
        sprites_->DrawSprite("spr_level_progress_bg_middle", 0, px, py, 65.0f, 0.9f, 0.0f, ColorRGBA::White(), -210.0f);
        sprites_->DrawSprite("spr_level_progress_bg_left", 0, px - 260.0f, py, 0.9f, 0.9f, 0.0f, ColorRGBA::White(), -210.0f);

        if (prog > 0.005f) {
            sprites_->DrawSprite("spr_level_progress_bar", 0, px + 3.6f, py,
                                 130.0f * prog + 1.8f, 1.8f, 0.0f, ColorRGBA::White(), -212.0f);
        }
        const int flags = std::clamp(totW, 1, 10);
        const float interval = 260.0f / static_cast<float>(flags);
        for (int i = 0; i < flags; ++i) {
            const float fy = (i < curW) ? py : (py + 12.0f);
            sprites_->DrawSprite("spr_level_progress_flag", 0,
                                 px - static_cast<float>(i + 1) * interval, fy,
                                 0.45f, 0.45f, 0.0f, ColorRGBA::White(), -213.0f);
        }
        sprites_->DrawSprite("spr_level_progress_icon", 0, px - 260.0f * prog, py,
                             0.9f, 0.9f, 0.0f, ColorRGBA::White(), -214.0f);

        sprites_->DrawSprite("spr_level_wave_text", 0, px - 340.0f, py - 38.0f,
                             1.8f, 1.8f, 0.0f, ColorRGBA::White(), -212.0f);
        if (curW < 10) {
            sprites_->DrawSprite("spr_level_wave_number", curW % 10, px - 340.0f, py - 38.0f,
                                 1.8f, 1.8f, 0.0f, ColorRGBA::White(), -213.0f);
        } else {
            sprites_->DrawSprite("spr_level_wave_number", (curW / 10) % 10, px - 350.0f, py - 38.0f,
                                 1.8f, 1.8f, 0.0f, ColorRGBA::White(), -213.0f);
            sprites_->DrawSprite("spr_level_wave_number", curW % 10, px - 330.0f, py - 38.0f,
                                 1.8f, 1.8f, 0.0f, ColorRGBA::White(), -213.0f);
        }

        if (text_) {
            text_->DrawTextStyled(activeBattleNode_.name, px - 252.0f, py - 52.0f, 16.0,
                                  hardMode_ ? 0xFFFF9A84u : 0xFFB6FF7Au, 290.0,
                                  TextStyleSpec::Button(false), -214.0f, false, true);
        }
    }

    // ==================== 11. Authentic BOSS HP Bar ====================
    if (activeBoss && sprites_) {
        const float bx = 540.0f;
        const float by = 1022.0f;
        const float barW = 540.0f;
        const float hpRate = std::clamp(activeBoss->hp / std::max(1.0f, activeBoss->maxHp), 0.0f, 1.0f);

        DrawRoundedPanel({bx, by + 2.0f, barW + 26.0f, 28.0f}, 0x261010D8u, 6.0f, -238.0f);
        sprites_->DrawSprite("spr_boss_hpbar_bar", 0, bx, by + 16.0f,
                             ((barW + 30.0f) * hpRate) * 0.5f, 1.8f, 0.0f, ColorRGBA::White(), -240.0f);
        sprites_->DrawSprite("spr_boss_hpbar_icon_bg", 0, bx, by, 0.9f, 0.9f, 0.0f, ColorRGBA::White(), -241.0f);
        sprites_->DrawSprite("spr_boss_hpbar_left", 0, bx, by + 16.0f, 0.45f, 0.45f, 0.0f, ColorRGBA::White(), -242.0f);
        sprites_->DrawSprite("spr_boss_hpbar_middle", 0, bx + 16.2f, by + 16.0f, barW / 3.0f, 1.8f, 0.0f, ColorRGBA::White(), -242.0f);
        sprites_->DrawSprite("spr_boss_hpbar_right", 0, bx + 16.2f + barW, by + 16.0f, 0.9f, 0.9f, 0.0f, ColorRGBA::White(), -242.0f);
        sprites_->DrawSprite("spr_boss_hpbar_name", 0, bx, by - 14.0f, 0.9f, 0.9f, 0.0f, ColorRGBA::White(), -242.0f);
        sprites_->DrawSprite(BossAvatarSprite(catalog_, activeBoss->enemyId), 0, bx - 46.0f, by,
                             1.45f, 1.45f, 0.0f, ColorRGBA::White(), -243.0f);

        if (text_) {
            std::string title = activeBoss->name;
            if (activeBossCount > 1) {
                title += " (×" + std::to_string(activeBossCount) + ")";
            }
            text_->DrawTextStyled(title, bx + 70.0f, by - 26.0f, 19.0, 0xFFFFF3C4u,
                                  220.0, TextStyleSpec::Body(true), -244.0f, true, true);
            char hpStr[96];
            std::snprintf(hpStr, sizeof(hpStr), "%.0f / %.0f (%d%%)",
                          std::max(0.0f, activeBoss->hp), activeBoss->maxHp,
                          static_cast<int>(std::round(hpRate * 100.0f)));
            const float barCenterX = bx + (16.2f + barW) * 0.5f;
            text_->DrawTextStyled(hpStr, barCenterX, by + 16.0f, 18.5, 0xFFFFFFFFu,
                                  barW, TextStyleSpec::HudDigit(true), -244.0f, true, true);
        }
    }

    // 11b. BattlePlayerSystem: active gem HUD/cooldowns, release banners, gem FX
    playerSys_.Render(renderer_, sprites_, text_, battle_, lastInput_, appTick_);

    // 12. Auto-pause protagonist placement tip, ground ghost & pointer follower.
    if (awaitingInitialPlayerPlacement_ && !pauseMenuOpen_ && sprites_) {
        const std::string pspr = playerSys_.GetPlayerSpriteName();
        const GridCoord agc = battle_.WorldToGrid(lastInput_.mouseX, lastInput_.mouseY + 35.0f);
        if (agc.valid && playerSys_.CanDeployAt(battle_, agc.col, agc.row)) {
            const WorldPos wp = battle_.GridToWorld(agc.col, agc.row);
            sprites_->DrawSprite(pspr, 0, wp.x, wp.y + 22.0f, 1.6f, 1.6f, 0.0f,
                                 ColorRGBA{1.0f, 1.0f, 1.0f, 0.5f}, 310.0f);
        }
        sprites_->DrawSprite(pspr, 0, lastInput_.mouseX, lastInput_.mouseY, 1.8f, 1.8f, 0.0f,
                             ColorRGBA::White(), -300.0f);
        sprites_->DrawSprite("spr_place_player_tip", 0, 960.0f, 540.0f, 1.8f, 1.8f, 0.0f,
                             ColorRGBA::White(), -390.0f);
    }

    // 13. Floating Held / Dragged Card or Shovel Follower (scale 1.8, alpha 1.0)
    if (heldSlotIdx_ >= 0 && heldSlotIdx_ < static_cast<int>(slots.size()) && sprites_) {
        const bool showFollower = draggingAction_ || !lastInput_.lastWasTouch;
        if (showFollower) {
            const auto& heldSlot = slots[static_cast<size_t>(heldSlotIdx_)];
            sprites_->DrawSprite(CardSpriteName(heldSlot.cardId, heldSlot.shape), 0,
                                 lastInput_.mouseX, lastInput_.mouseY,
                                 1.8f, 1.8f, 0.0f, ColorRGBA::White(), -300.0f);
        }
    } else if (holdingShovel_ && sprites_) {
        sprites_->DrawSprite(shovelSpr, 0, lastInput_.mouseX, lastInput_.mouseY,
                             1.6f, 1.6f, -0.22f, ColorRGBA::White(), -300.0f);
    }

    // ==================== 14. Authentic spr_pause_menu Dialog ====================
    if (pauseMenuOpen_) {
        if (pauseDimEnabled_) {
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
        DrawRoundedPanel({0.0f, 0.0f, kLogicalWidth, kLogicalHeight}, 0x000000B2u, 0.0f, -500.0f);

        if (win && settlementStage_ == 1) {
            // Second stage: left stats / right rewards, white text on dark overlay.
            if (text_) {
                const int totalSec = static_cast<int>(battle_.GetBattleTick() / 60u);
                text_->DrawTextStyled("通关统计", 630.0f, 225.0f, 24.0, 0xFFFFFFFFu, 420.0,
                                      TextStyleSpec::Button(false), -510.0f);
                char timeLine[96];
                std::snprintf(timeLine, sizeof(timeLine), "通关时间：%d:%02d",
                              totalSec / 60, totalSec % 60);
                char cardLossLine[96];
                std::snprintf(cardLossLine, sizeof(cardLossLine), "卡片损失：%d", battle_.GetCardLossCount());
                char catLossLine[96];
                std::snprintf(catLossLine, sizeof(catLossLine), "猫损失：%d", battle_.GetCatLossCount());
                const int difficulty = progression_.GetGameDifficulty(saveData_);
                const std::string diffLine = "难度：" + progression_.GetDifficultyName(difficulty);
                text_->DrawTextStyled(timeLine, 630.0f, 260.0f, 22.0, 0xFFFFFFFFu, 460.0,
                                      TextStyleSpec::Body(false), -510.0f);
                text_->DrawTextStyled(cardLossLine, 630.0f, 288.0f, 22.0, 0xFFFFFFFFu, 460.0,
                                      TextStyleSpec::Body(false), -510.0f);
                text_->DrawTextStyled(catLossLine, 630.0f, 316.0f, 22.0, 0xFFFFFFFFu, 460.0,
                                      TextStyleSpec::Body(false), -510.0f);
                text_->DrawTextStyled(diffLine, 630.0f, 344.0f, 22.0, 0xFFFFFFFFu, 460.0,
                                      TextStyleSpec::Body(false), -510.0f);

                text_->DrawTextStyled("关卡奖励", 1200.0f, 225.0f, 24.0, 0xFFFFFFFFu, 520.0,
                                      TextStyleSpec::Button(false), -510.0f);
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
                        if (lastVictorySummary_.expGranted > 0) {
                            rightLines.push_back("经验：+" + std::to_string(lastVictorySummary_.expGranted));
                        }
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
                    }
                }
                float ry = 260.0f;
                for (size_t i = 0; i < rightLines.size(); ++i) {
                    const bool isHint = yellowLast && (i + 1 == rightLines.size());
                    const uint32_t col = isHint ? 0xFFFFE680u : 0xFFFFFFFFu;
                    text_->DrawTextStyled(rightLines[i], 1200.0f, ry, 21.0, col, 650.0,
                                          TextStyleSpec::Body(false), -510.0f);
                    ry += 25.0f;
                }
                text_->DrawTextStyled("左键点击或按空格键继续……", 960.0f, 990.0f, 24.0, 0xFFFFFFFFu,
                                      520.0, TextStyleSpec::Body(true), -512.0f, true, true);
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
