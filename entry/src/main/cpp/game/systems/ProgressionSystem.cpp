#include "game/systems/ProgressionSystem.h"

#include "engine/JsonLite.h"
#include "platform/OhosLog.h"

#include <sys/stat.h>
#include <unistd.h>

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>

namespace fvm {

namespace {

constexpr int kLogicFramesPerSec = 60;

int ParseIntSafe(const std::string& text, int fallback = 0) {
    if (text.empty()) return fallback;
    char* end = nullptr;
    const long val = std::strtol(text.c_str(), &end, 10);
    if (end == text.c_str()) return fallback;
    return static_cast<int>(val);
}

void FillFloatVec(const JsonValue* v, std::vector<float>& out) {
    out.clear();
    if (!v) return;
    if (v->IsNumber()) {
        out.push_back(v->AsFloat());
        return;
    }
    if (v->IsArray()) {
        out.reserve(v->arrVal.size());
        for (const auto& elem : v->arrVal) {
            if (elem.IsNumber()) {
                out.push_back(elem.AsFloat());
            }
        }
    }
}

void FillIntVec(const JsonValue* v, std::vector<int>& out) {
    out.clear();
    if (!v) return;
    if (v->IsNumber()) {
        out.push_back(v->AsInt());
        return;
    }
    if (v->IsArray()) {
        out.reserve(v->arrVal.size());
        for (const auto& elem : v->arrVal) {
            if (elem.IsNumber()) {
                out.push_back(elem.AsInt());
            }
        }
    }
}

void FillStringVec(const JsonValue* v, std::vector<std::string>& out) {
    out.clear();
    if (!v) return;
    if (v->IsString() && !v->strVal.empty()) {
        out.push_back(v->strVal);
        return;
    }
    if (v->IsArray()) {
        out.reserve(v->arrVal.size());
        for (const auto& elem : v->arrVal) {
            if (elem.IsString() && !elem.strVal.empty()) {
                out.push_back(elem.strVal);
            }
        }
    }
}

TerrainType ParseCustomTerrain(const std::string& t) {
    if (t == "water") return TerrainType::Water;
    if (t == "void" || t == "air" || t == "empty") return TerrainType::Void;
    if (t == "lava") return TerrainType::Lava;
    if (t == "ice") return TerrainType::Ice;
    if (t == "desert" || t == "sand") return TerrainType::DesertSand;
    if (t == "camp" || t == "camp_ground") return TerrainType::CampGround;
    if (t == "blocked") return TerrainType::Blocked;
    return TerrainType::Normal;
}

bool GetSettingFlag(const SaveData& save, const std::string& key) {
    auto it = save.settings.find(key);
    return it != save.settings.end() && it->second;
}

int GetMapInt(const std::unordered_map<std::string, int>& m, const std::string& key, int def = 0) {
    auto it = m.find(key);
    return it != m.end() ? it->second : def;
}

const char* ShovelLevelToKey(ShovelLevel level) {
    switch (level) {
        case ShovelLevel::Copper: return "copper";
        case ShovelLevel::Silver: return "silver";
        case ShovelLevel::Gold: return "gold";
        case ShovelLevel::Normal:
        default: return "normal";
    }
}

ShovelLevel ShovelKeyToLevel(const std::string& key) {
    if (key == "copper") return ShovelLevel::Copper;
    if (key == "silver") return ShovelLevel::Silver;
    if (key == "gold") return ShovelLevel::Gold;
    return ShovelLevel::Normal;
}

bool ShovelTargetFromUnlockItemId(const std::string& id, ShovelLevel& out) {
    if (id == "copper_shovel" || id == "shovel_copper") {
        out = ShovelLevel::Copper;
        return true;
    }
    if (id == "silver_shovel" || id == "shovel_silver") {
        out = ShovelLevel::Silver;
        return true;
    }
    if (id == "gold_shovel" || id == "shovel_gold") {
        out = ShovelLevel::Gold;
        return true;
    }
    return false;
}

std::string EscapeJsonString(const std::string& in) {
    std::string out;
    out.reserve(in.size() + 8);
    for (unsigned char c : in) {
        switch (c) {
            case '"': out += "\\\""; break;
            case '\\': out += "\\\\"; break;
            case '\n': out += "\\n"; break;
            case '\r': out += "\\r"; break;
            case '\t': out += "\\t"; break;
            default:
                if (c < 0x20) {
                    char buf[8];
                    std::snprintf(buf, sizeof(buf), "\\u%04x", static_cast<unsigned>(c));
                    out += buf;
                } else {
                    out.push_back(static_cast<char>(c));
                }
                break;
        }
    }
    return out;
}

struct CustomDeckTable {
    std::string names[6];
    std::vector<std::string> decks[6];
};

CustomDeckTable LoadCustomDeckTable(const SaveData& save) {
    CustomDeckTable table{};
    for (int i = 0; i < 6; ++i) {
        table.names[i] = "\xE5\x8D\xA1\xE7\xBB\x84" + std::to_string(i + 1);
    }
    auto it = save.pcMeta.find("pc_saved_decks_json");
    if (it == save.pcMeta.end() || it->second.empty()) {
        if (!save.activeDeck.empty()) {
            table.decks[0] = save.activeDeck;
        }
        return table;
    }
    JsonValue root;
    if (!ParseJsonLenient(it->second, root) || !root.IsArray()) {
        if (!save.activeDeck.empty()) {
            table.decks[0] = save.activeDeck;
        }
        return table;
    }
    for (int i = 0; i < 6 && i < static_cast<int>(root.arrVal.size()); ++i) {
        const JsonValue& entry = root.arrVal[static_cast<size_t>(i)];
        if (!entry.IsObject()) continue;
        const std::string nm = entry.GetString("name");
        if (!nm.empty()) table.names[i] = nm;
        const JsonValue* cid = entry.Get("card_id");
        if (cid && cid->IsArray()) {
            for (const auto& ce : cid->arrVal) {
                if (ce.IsString() && !ce.strVal.empty()) {
                    table.decks[i].push_back(ce.strVal);
                }
            }
        }
    }
    return table;
}

std::string SerializeCustomDeckTable(const CustomDeckTable& table) {
    std::string out = "[";
    for (int i = 0; i < 6; ++i) {
        if (i > 0) out += ",";
        out += "{\"name\":\"";
        out += EscapeJsonString(table.names[i]);
        out += "\",\"card_id\":[";
        for (size_t j = 0; j < table.decks[i].size(); ++j) {
            if (j > 0) out += ",";
            out += "\"";
            out += EscapeJsonString(table.decks[i][j]);
            out += "\"";
        }
        out += "]}";
    }
    out += "]";
    return out;
}

bool ExtractRewardsJsonSlice(const uint8_t* bytes, size_t len, std::string& outSlice) {
    outSlice.clear();
    while (len > 0 && bytes[len - 1] == 0) {
        --len;
    }
    if (len < 12) return false;
    const char* data = reinterpret_cast<const char*>(bytes);
    const char* needle = "\"rewards\"";
    const size_t needleLen = 9;

    const char* hit = nullptr;
    for (size_t i = 0; i + needleLen < len; ++i) {
        if (data[i] == '"' && std::memcmp(data + i, needle, needleLen) == 0) {
            hit = data + i;
            break;
        }
    }
    if (!hit) return false;

    size_t pos = static_cast<size_t>(hit - data) + needleLen;
    while (pos < len && data[pos] != '[') {
        if (data[pos] == '}' || data[pos] == '{') return false;
        ++pos;
    }
    if (pos >= len || data[pos] != '[') return false;

    const size_t start = pos;
    int depth = 0;
    bool inStr = false;
    bool esc = false;
    for (size_t i = start; i < len; ++i) {
        const char c = data[i];
        if (inStr) {
            if (esc) {
                esc = false;
            } else if (c == '\\') {
                esc = true;
            } else if (c == '"') {
                inStr = false;
            }
        } else {
            if (c == '"') {
                inStr = true;
            } else if (c == '[') {
                ++depth;
            } else if (c == ']') {
                --depth;
                if (depth == 0) {
                    outSlice.assign(data + start, i - start + 1);
                    return true;
                }
            }
        }
    }
    return false;
}

void ParseLevelDropEntry(const JsonValue& obj, LevelDropTable& out) {
    out = LevelDropTable{};
    if (!obj.IsObject()) return;
    out.gold = std::max(0, obj.GetInt("gold", 0));
    out.playerLevelUnlock = std::max(0, obj.GetInt("player_level", 0));
    out.skillLevelUnlock = std::max(0, obj.GetInt("skill_level", 0));
    if (const JsonValue* items = obj.Get("items"); items && items->IsArray()) {
        for (const auto& it : items->arrVal) {
            const std::string itemId = it.GetString("id");
            const int amt = it.GetInt("amount", 0);
            if (!itemId.empty() && amt > 0) {
                out.items.emplace_back(itemId, amt);
            }
        }
    }
    FillStringVec(obj.Get("card_unlock"), out.cardUnlocks);
    FillStringVec(obj.Get("weapon_unlock"), out.weaponUnlocks);
    FillStringVec(obj.Get("gem_unlock"), out.gemUnlocks);
}

bool IsBombCardId(const std::string& cid) {
    // Matches obj_task_manager/Create_0.gml card_group.bomb 1:1.
    return cid == "coke_bomb" || cid == "kettle_bomb" || cid == "flour_sack" ||
           cid == "steel_wool" || cid == "mouse_clip" || cid == "wine_bottle_bomb" ||
           cid == "skewer_bomb" || cid == "whisky_bomb" || cid == "aquarius_elve" ||
           cid == "chili_powder" || cid == "rabbit_lantern" || cid == "delicacy_firework";
}

bool IsSlotUnlockRewardLevel(const std::string& levelId) {
    // Matches obj_battle_pause_manager/Create_0.gml:9 unlock_slot_levels (+1 slot on first clear).
    return levelId == "cookie_island" || levelId == "salad_island_land" ||
           levelId == "salad_island_water" || levelId == "champagne_island_land" ||
           levelId == "champagne_island_water" || levelId == "cocoa_island_daytime" ||
           levelId == "curry_island_night";
}

bool EnsureParentDirs(const std::string& filePath) {
    if (filePath.empty()) return false;
    std::string accum;
    accum.reserve(filePath.size());
    for (size_t i = 0; i < filePath.size(); ++i) {
        const char ch = filePath[i];
        if ((ch == '/' || ch == '\\') && i > 0) {
            struct stat st{};
            if (::stat(accum.c_str(), &st) != 0) {
                if (::mkdir(accum.c_str(), 0755) != 0) {
                    if (::stat(accum.c_str(), &st) != 0) return false;
                }
            }
        }
        accum.push_back(ch);
    }
    return true;
}

bool IsGlobalConfigMetaKey(const std::string& key) {
    return key == "pc_difficulty" || key == "pc_save_slot" ||
           (key.size() >= 4 && key.compare(0, 4, "cfg_") == 0);
}

std::string MapIniSettingKeyToMetaKey(const std::string& iniKey) {
    if (iniKey == "difficulty") return "pc_difficulty";
    if (iniKey == "save_slot") return "pc_save_slot";
    if (iniKey == "music_volume") return "cfg_bgm_vol";
    if (iniKey == "sound_volume") return "cfg_sfx_vol";
    if (iniKey == "screen_shake") return "cfg_screen_shake";
    if (iniKey == "screen_flash") return "cfg_screen_flash";
    if (iniKey == "card_hpbar") return "cfg_card_hp_bar";
    if (iniKey == "enemy_hpbar") return "cfg_enemy_hp_bar";
    if (iniKey == "quick_placement") return "cfg_quick_place";
    if (iniKey == "replace_placement") return "cfg_replace_place";
    if (iniKey == "lose_focus_pause") return "cfg_lose_focus_pause";
    if (iniKey == "ui_anim") return "cfg_ui_anim";
    if (iniKey == "fullscreen") return "cfg_fullscreen";
    if (iniKey == "tex_fliter" || iniKey == "tex_filter") return "cfg_tex_filter";
    if (iniKey == "borderless_window") return "cfg_borderless_window";
    if (IsGlobalConfigMetaKey(iniKey)) return iniKey;
    return "";
}

void SyncLevelGatedTaskHeads(SaveData& save, const std::vector<TaskDef>& tasks) {
    auto unlockHead = [&](const char* tid) {
        if (tasks.empty()) {
            save.settings[std::string("task_unlocked:") + tid] = true;
            return;
        }
        for (const auto& t : tasks) {
            if (t.id == tid) {
                save.settings[std::string("task_unlocked:") + tid] = true;
                return;
            }
        }
    };
    if (save.playerLevel >= 20) {
        unlockHead("undersea_level_0");
        unlockHead("camp_level_0");
        unlockHead("desert_level_0");
    }
    if (save.playerLevel >= 36) {
        unlockHead("ruins_level_0");
    }
}

bool IsFishboneCardId(const std::string& cid) {
    return cid == "fishbone" || cid == "iron_fishbone" || cid == "sugar_roxburghii";
}

bool IsPultCardId(const std::string& cid) {
    return cid == "salad_pult" || cid == "stinky_tofu_pult" || cid == "egg_boiler_pult" ||
           cid == "ice_egg_boiler_pult" || cid == "chocolate_pult" || cid == "sugar_ball_pult" ||
           cid == "roast_lizard_pult" || cid == "pan_fried_bun";
}

bool IsBaseFlameCardId(const std::string& cid) {
    return cid == "small_fire" || cid == "goblet_lamp";
}

bool MatchesProhibitedCardType(const std::string& cardId, const std::string& limitType) {
    if (limitType == "bomb") return IsBombCardId(cardId);
    if (limitType == "fishbone") return IsFishboneCardId(cardId);
    if (limitType == "pult") return IsPultCardId(cardId);
    if (limitType == "base_flame") return IsBaseFlameCardId(cardId);
    return cardId == limitType;
}

int ChapterTierMultiplier(const std::string& mapId) {
    if (mapId == "delicious_island") return 1;
    if (mapId == "tower_cake") return 2;
    if (mapId == "volcanic_island") return 2;
    if (mapId == "explore_camp") return 3;
    if (mapId == "undersea_vortex") return 3;
    if (mapId == "floating_island") return 4;
    if (mapId == "volcanic_ruins") return 4;
    if (mapId == "desert_trip") return 5;
    return 1;
}

std::string GemStatNumber(double value) {
    if (std::fabs(value - std::round(value)) < 0.0001) {
        return std::to_string(static_cast<long long>(std::llround(value)));
    }
    const double rounded = std::round(value * 100.0) / 100.0;
    char buf[64];
    std::snprintf(buf, sizeof(buf), "%.2f", rounded);
    std::string text(buf);
    while (text.size() > 1 && text.back() == '0') text.pop_back();
    if (!text.empty() && text.back() == '.') text.pop_back();
    if (text == "-0") text = "0";
    return text;
}

std::string GemStatLabel(const std::string& key) {
    if (key == "range") return "范围";
    if (key == "cooldown") return "冷却时间";
    if (key == "first_cooldown") return "初始冷却";
    if (key == "star_amount") return "星星数量";
    if (key == "max_time") return "持续时间";
    if (key == "flame_value" || key == "value") return "火苗产量";
    if (key == "flame_amount") return "火苗数量";
    if (key == "ice_time") return "减速时间";
    if (key == "hp_increase") return "生命值";
    if (key == "first_produce_delay") return "首次生产";
    if (key == "cycle") return "生产间隔";
    if (key == "atk") return "攻击力";
    if (key == "max_hp_increase") return "生命上限";
    if (key == "atk_ratio") return "攻击力加成";
    return key;
}

std::string GemStatUnit(const std::string& key) {
    if (key == "range") return "行";
    if (key == "cooldown" || key == "first_cooldown" || key == "max_time" ||
        key == "ice_time" || key == "first_produce_delay" || key == "cycle") {
        return "秒";
    }
    if (key == "atk_ratio") return "%";
    return "";
}

std::vector<std::string> GemStatFieldKeys(const std::string& gemId) {
    if (gemId == "laser_gem" || gemId == "cateye_gem") {
        return {"range", "cooldown", "first_cooldown"};
    }
    if (gemId == "bomb_gem" || gemId == "freeze_gem") {
        return {"cooldown", "first_cooldown"};
    }
    if (gemId == "starlight_gem") return {"cooldown", "first_cooldown", "star_amount"};
    if (gemId == "holy_gem") return {"cooldown", "first_cooldown", "max_time"};
    if (gemId == "flame_recover_gem") {
        return {"cooldown", "first_cooldown", "flame_value", "flame_amount"};
    }
    if (gemId == "transform_gem") return {"value"};
    if (gemId == "ice_gem") return {"ice_time"};
    if (gemId == "health_gem") return {"hp_increase"};
    if (gemId == "produce_gem") return {"first_produce_delay", "cycle", "flame_value"};
    if (gemId == "slow_down_gem") return {"cooldown"};
    if (gemId == "bleed_gem") return {"atk"};
    if (gemId == "guard_gem") return {"max_hp_increase"};
    if (gemId == "strength_gem") return {"atk_ratio"};
    return {};
}

float Base4399CraftRateForTargetStar(int targetStar) {
    switch (targetStar) {
        case 1: return 95.0f;
        case 2: return 92.0f;
        case 3: return 90.0f;
        case 4: return 88.0f;
        case 5: return 85.0f;
        case 6: return 80.0f;
        case 7: return 75.0f;
        case 8: return 72.0f;
        case 9: return 68.0f;
        case 10: return 62.0f;
        case 11: return 56.0f;
        case 12: return 50.0f;
        case 13: return 45.0f;
        case 14: return 40.0f;
        case 15: return 35.0f;
        case 16: return 30.0f;
        default: return 0.0f;
    }
}

} // namespace

// ============================================================================
// CookbookBonuses Helpers
// ============================================================================

const CardStatBonus* CookbookBonuses::FindCardBonus(const std::string& cardId) const {
    auto it = perCard.find(cardId);
    return it != perCard.end() ? &it->second : nullptr;
}

CardDef CookbookBonuses::ApplyToCardDef(const CardDef& base) const {
    CardDef out = base;
    const CardStatBonus* cb = FindCardBonus(base.id);
    const bool isGobletFastGrow = (grapeWineFastGrow && base.id == "goblet_lamp");
    const bool isCherryPudding = (base.id == "cherry_pudding");
    if (!cb && !isGobletFastGrow && !isCherryPudding) {
        return out;
    }
    for (auto& shape : out.shapes) {
        for (size_t s = 0; s < static_cast<size_t>(kMaxCardStars); ++s) {
            if (cb) {
                shape.hp[s] = std::max(1.0f, shape.hp[s] * cb->hpMul + cb->hpAdd);
                shape.atk[s] = std::max(0.0f, shape.atk[s] * cb->atkMul + cb->atkAdd);
                const int newCost = static_cast<int>(std::lround(static_cast<float>(shape.cost[s]) * cb->costMul)) + cb->costAdd;
                shape.cost[s] = std::max(0, newCost);
                const int newCd = static_cast<int>(std::lround(static_cast<float>(shape.cooldown[s]) * cb->cooldownMul)) + cb->cooldownAddFrames;
                shape.cooldown[s] = std::max(1, newCd);
                const int newCycle = static_cast<int>(std::lround(static_cast<float>(shape.cycle[s]) * cb->cycleMul)) + cb->cycleAddFrames;
                shape.cycle[s] = std::max(1, newCycle);
            }
            if (isGobletFastGrow) {
                // Upstream obj_goblet_lamp/Create_0.gml:23 reduces grow_time from 90*60 to 60*60 frames.
                shape.range[s] = 60.0f * 60.0f;
            }
            if (isCherryPudding) {
                // Upstream obj_cherry_pudding/Step_0.gml:10 & Other_11.gml: self-heal (+10/s) and
                // 250px x +-1 row TrueDamage reflect activate across all shapes iff pineapple_pudding is equipped.
                shape.range[s] = pineapplePuddingReflect ? 250.0f : 0.0f;
            }
        }
    }
    return out;
}

// ============================================================================
// ProgressionSystem Construction & Static Rules
// ============================================================================

ProgressionSystem::ProgressionSystem() {
    InitStaticMaterialsAndCraftRules();
}

void ProgressionSystem::InitStaticMaterialsAndCraftRules() {
    // 15 authentic materials from scripts/material_init/material_init.gml
    materials_ = {
        {"natural_spices", "天然香料", "天然香料：强化1~6星卡片所需材料", 0, 0, 0, "secret_spices"},
        {"secret_spices", "秘制香料", "秘制香料：强化7~10星卡片所需材料\n在火山岛关卡获取", 1, 1, 0, "royal_spices"},
        {"royal_spices", "皇室香料", "皇室香料：强化11~16星卡片所需材料\n在浮空岛卤料花园之后的关卡获取", 2, 2, 0, ""},
        {"clover_1", "1级四叶草", "1级四叶草：将卡片突破至7星所需材料\n在深渊岛之后的关卡获取", 3, 0, 1, "clover_2"},
        {"clover_2", "2级四叶草", "2级四叶草：将卡片突破至10星所需材料\n在火山岛雪顶火山之后的关卡获取", 4, 1, 1, "clover_3"},
        {"clover_3", "3级四叶草", "3级四叶草：将卡片突破至13星所需材料\n在浮空岛十三香中心岛之后的关卡获取", 5, 2, 1, "clover_4"},
        {"clover_4", "4级四叶草", "4级四叶草：将卡片突破至14星所需材料", 9, 3, 1, ""},
        {"less_crystal", "初级强化水晶", "初级强化水晶：强化1~5星宝石所需材料", 6, 0, 2, "middle_crystal"},
        {"middle_crystal", "中级强化水晶", "中级强化水晶：强化6~10星宝石所需材料\n在火山岛关卡获取", 7, 1, 2, "advanced_crystal"},
        {"advanced_crystal", "高级强化水晶", "高级强化水晶：强化11~15星宝石所需材料", 8, 2, 2, ""},
        {"copper_cookbook_fragment", "铜食谱碎片", "铜食谱碎片：解锁上等佳肴槽位所需材料\n在火山遗迹的瀑布遗迹获取", 10, 0, 3, "silver_cookbook_fragment"},
        {"silver_cookbook_fragment", "银食谱碎片", "银食谱碎片：解锁秘制佳肴槽位所需材料\n在火山遗迹的丛林遗迹获取", 11, 1, 3, "gold_cookbook_fragment"},
        {"gold_cookbook_fragment", "金食谱碎片", "金食谱碎片：解锁极品佳肴槽位所需材料\n在火山遗迹的基地遗迹获取", 12, 2, 3, ""},
        {"less_camp_coin", "补给币", "补给币：购买番外卡片一转所需货币\n通关探险营地关卡获取", 13, 0, 4, "camp_coin"},
        {"camp_coin", "营地金币", "营地金币：购买番外卡片二转所需货币\n完成探险营地支线任务获取", 14, 1, 4, ""},
    };
    materialIndex_.clear();
    for (size_t i = 0; i < materials_.size(); ++i) {
        materialIndex_[materials_[i].id] = i;
    }

    // Card star craft rules (1..16) from scripts/craft_rule_init/craft_rule_init.gml
    cardCraftRules_[0] = {0, "none", 0, "none", 0, 0};
    cardCraftRules_[1] = {1, "natural_spices", 5, "none", 0, 300};
    cardCraftRules_[2] = {2, "natural_spices", 10, "none", 0, 300};
    cardCraftRules_[3] = {3, "natural_spices", 15, "none", 0, 300};
    cardCraftRules_[4] = {4, "natural_spices", 25, "none", 0, 300};
    cardCraftRules_[5] = {5, "natural_spices", 35, "none", 0, 300};
    cardCraftRules_[6] = {6, "natural_spices", 55, "none", 0, 400};
    cardCraftRules_[7] = {7, "secret_spices", 55, "clover_1", 1, 400};
    cardCraftRules_[8] = {8, "secret_spices", 100, "none", 0, 700};
    cardCraftRules_[9] = {9, "secret_spices", 150, "none", 0, 700};
    cardCraftRules_[10] = {10, "secret_spices", 150, "clover_2", 2, 1300};
    cardCraftRules_[11] = {11, "royal_spices", 200, "none", 0, 2600};
    cardCraftRules_[12] = {12, "royal_spices", 245, "none", 0, 2600};
    cardCraftRules_[13] = {13, "royal_spices", 300, "clover_3", 3, 5200};
    cardCraftRules_[14] = {14, "royal_spices", 355, "clover_4", 4, 5200};
    cardCraftRules_[15] = {15, "royal_spices", 420, "none", 0, 10000};
    cardCraftRules_[16] = {16, "royal_spices", 500, "none", 0, 10000};

    // Gem upgrade craft rules (1..15) from scripts/craft_rule_init/craft_rule_init.gml
    gemCraftRules_[0] = {0, "none", 0, 0};
    gemCraftRules_[1] = {1, "less_crystal", 5, 300};
    gemCraftRules_[2] = {2, "less_crystal", 10, 300};
    gemCraftRules_[3] = {3, "less_crystal", 15, 300};
    gemCraftRules_[4] = {4, "less_crystal", 25, 300};
    gemCraftRules_[5] = {5, "less_crystal", 35, 300};
    gemCraftRules_[6] = {6, "middle_crystal", 55, 400};
    gemCraftRules_[7] = {7, "middle_crystal", 75, 400};
    gemCraftRules_[8] = {8, "middle_crystal", 100, 700};
    gemCraftRules_[9] = {9, "middle_crystal", 130, 700};
    gemCraftRules_[10] = {10, "middle_crystal", 160, 1300};
    gemCraftRules_[11] = {11, "advanced_crystal", 200, 2600};
    gemCraftRules_[12] = {12, "advanced_crystal", 245, 2600};
    gemCraftRules_[13] = {13, "advanced_crystal", 300, 5200};
    gemCraftRules_[14] = {14, "advanced_crystal", 355, 5200};
    gemCraftRules_[15] = {15, "advanced_crystal", 420, 10000};
}

// ============================================================================
// 1. Data Loading
// ============================================================================

bool ProgressionSystem::LoadAll(const IFileSystem& fs, const DataCatalog& catalog, std::string* errOut) {
    loaded_ = false;
    allCatalogCardIds_.clear();
    cardDisplayNames_.clear();
    cardMaxShapeByCatalog_.clear();
    for (const auto& c : catalog.GetCards()) {
        allCatalogCardIds_.push_back(c.id);
        const std::string dispName = c.GetShape(0).name;
        cardDisplayNames_[c.id] = dispName.empty() ? c.id : dispName;
        const int maxSh = c.shapes.empty() ? 0 : static_cast<int>(c.shapes.size()) - 1;
        cardMaxShapeByCatalog_[c.id] = std::clamp(maxSh, 0, kMaxCardShapeIndex);
    }

    if (!LoadWeaponsAndGems(fs, errOut)) return false;
    if (!LoadAttires(fs, errOut)) return false;
    if (!LoadCookbooks(fs, errOut)) return false;
    if (!LoadShopGoods(fs, errOut)) return false;
    if (!LoadTasks(fs, errOut)) return false;
    if (!LoadInfoIsland(fs, errOut)) return false;
    if (!LoadMapProgressionAndLevelDrops(fs, catalog, errOut)) return false;

    // Normalize info_island display order using canonical catalog ordering
    {
        std::vector<std::string> orderedCards;
        orderedCards.reserve(infoCards_.size());
        for (const auto& c : catalog.GetCards()) {
            if (infoCards_.find(c.id) != infoCards_.end()) {
                orderedCards.push_back(c.id);
            }
        }
        std::vector<std::string> extra;
        for (const auto& kv : infoCards_) {
            if (std::find(orderedCards.begin(), orderedCards.end(), kv.first) == orderedCards.end()) {
                extra.push_back(kv.first);
            }
        }
        std::sort(extra.begin(), extra.end());
        orderedCards.insert(orderedCards.end(), extra.begin(), extra.end());
        infoCardOrder_ = std::move(orderedCards);
    }
    {
        std::vector<std::string> orderedLevels;
        orderedLevels.reserve(infoLevels_.size());
        for (const auto& m : catalog.GetMaps()) {
            for (const auto& lv : m.levels) {
                if (infoLevels_.find(lv.id) != infoLevels_.end() &&
                    std::find(orderedLevels.begin(), orderedLevels.end(), lv.id) == orderedLevels.end()) {
                    orderedLevels.push_back(lv.id);
                }
            }
        }
        std::vector<std::string> extra;
        for (const auto& kv : infoLevels_) {
            if (std::find(orderedLevels.begin(), orderedLevels.end(), kv.first) == orderedLevels.end()) {
                extra.push_back(kv.first);
            }
        }
        std::sort(extra.begin(), extra.end());
        orderedLevels.insert(orderedLevels.end(), extra.begin(), extra.end());
        infoLevelOrder_ = std::move(orderedLevels);
    }
    {
        std::vector<std::string> orderedEnemies;
        orderedEnemies.reserve(infoEnemies_.size());
        for (const auto& e : catalog.GetEnemies()) {
            if (infoEnemies_.find(e.id) != infoEnemies_.end()) {
                orderedEnemies.push_back(e.id);
            }
        }
        for (const auto& b : catalog.GetBosses()) {
            if (infoEnemies_.find(b.id) != infoEnemies_.end() &&
                std::find(orderedEnemies.begin(), orderedEnemies.end(), b.id) == orderedEnemies.end()) {
                orderedEnemies.push_back(b.id);
            }
        }
        std::vector<std::string> extra;
        for (const auto& kv : infoEnemies_) {
            if (std::find(orderedEnemies.begin(), orderedEnemies.end(), kv.first) == orderedEnemies.end()) {
                extra.push_back(kv.first);
            }
        }
        std::sort(extra.begin(), extra.end());
        orderedEnemies.insert(orderedEnemies.end(), extra.begin(), extra.end());
        infoEnemyOrder_ = std::move(orderedEnemies);
    }

    loaded_ = true;
    FVM_LOGI("ProgressionSystem loaded: %zu weapons, %zu gems, %zu attires, %zu cookbooks, %zu shop goods, %zu tasks, info(%zu/%zu/%zu)",
             weapons_.size(), gems_.size(), attires_.size(), cookbooks_.size(),
             shopGoods_.size(), tasks_.size(),
             infoCards_.size(), infoLevels_.size(), infoEnemies_.size());
    return true;
}

bool ProgressionSystem::LoadWeaponsAndGems(const IFileSystem& fs, std::string* errOut) {
    std::vector<uint8_t> raw;
    if (!fs.ReadRawFile("data/weapons.json", raw)) {
        if (errOut) *errOut = "Cannot read data/weapons.json";
        return false;
    }
    JsonValue root;
    if (!ParseJsonLenient(reinterpret_cast<const char*>(raw.data()), raw.size(), root, errOut)) {
        return false;
    }
    const JsonValue* wArr = root.Get("weapons");
    const JsonValue* gArr = root.Get("gems");
    if (!wArr || !wArr->IsArray() || !gArr || !gArr->IsArray()) {
        if (errOut) *errOut = "weapons.json missing 'weapons' or 'gems' array";
        return false;
    }

    weapons_.clear();
    weaponIndex_.clear();
    weapons_.reserve(wArr->arrVal.size());
    for (const auto& item : wArr->arrVal) {
        WeaponDef def{};
        def.id = item.GetString("id");
        if (def.id.empty()) continue;
        def.name = item.GetString("name", def.id);
        def.description = item.GetString("description");
        def.sprite = item.GetString("sprite");
        def.icon = item.GetString("icon", def.sprite);
        def.obj = item.GetString("obj");
        def.slot = item.GetString("slot", "main_weapon");
        def.atk = item.GetFloat("atk", 0.0f);
        def.cycle = item.GetInt("cycle", 0);
        def.hpIncrease = item.GetFloat("hp_increase", 0.0f);
        FillFloatVec(item.Get("atk_impact"), def.atkImpact);
        FillIntVec(item.Get("cycle_impact"), def.cycleImpact);
        def.numericId = static_cast<int>(weapons_.size()) + 1;
        weaponIndex_[def.id] = weapons_.size();
        weapons_.push_back(std::move(def));
    }

    gems_.clear();
    gemIndex_.clear();
    gems_.reserve(gArr->arrVal.size());
    for (const auto& item : gArr->arrVal) {
        GemDef def{};
        def.id = item.GetString("id");
        if (def.id.empty()) continue;
        def.name = item.GetString("name", def.id);
        def.description = item.GetString("description");
        def.icon = item.GetString("icon");
        def.slot = item.GetString("slot", "main_weapon");
        if (const JsonValue* objVal = item.Get("obj"); objVal && objVal->IsString()) {
            def.obj = objVal->strVal;
        }
        def.maxLevel = std::clamp(item.GetInt("max_level", 15), 1, 15);
        def.firstCooldown = item.GetInt("first_cooldown", 0);
        def.hpIncrease = item.GetFloat("hp_increase", 0.0f);
        def.firstProduceDelay = item.GetInt("first_produce_delay", 0);
        FillFloatVec(item.Get("cooldown"), def.cooldown);
        FillIntVec(item.Get("range"), def.range);
        FillIntVec(item.Get("flame_value"), def.flameValue);
        FillIntVec(item.Get("flame_amount"), def.flameAmount);
        FillIntVec(item.Get("star_amount"), def.starAmount);
        FillFloatVec(item.Get("max_time"), def.maxTime);
        FillIntVec(item.Get("value"), def.value);
        FillFloatVec(item.Get("ice_time"), def.iceTime);
        FillIntVec(item.Get("cycle"), def.cycle);
        FillFloatVec(item.Get("atk"), def.atk);
        FillFloatVec(item.Get("max_hp_increase"), def.maxHpIncrease);
        FillFloatVec(item.Get("atk_ratio"), def.atkRatio);
        def.numericId = static_cast<int>(gems_.size()) + 1;
        gemIndex_[def.id] = gems_.size();
        gems_.push_back(std::move(def));
    }
    return !weapons_.empty() && !gems_.empty();
}

bool ProgressionSystem::LoadAttires(const IFileSystem& fs, std::string* errOut) {
    std::vector<uint8_t> raw;
    if (!fs.ReadRawFile("data/attires.json", raw)) {
        if (errOut) *errOut = "Cannot read data/attires.json";
        return false;
    }
    JsonValue root;
    if (!ParseJsonLenient(reinterpret_cast<const char*>(raw.data()), raw.size(), root, errOut)) {
        return false;
    }
    const JsonValue* arr = root.Get("attires");
    if (!arr || !arr->IsArray()) {
        if (errOut) *errOut = "attires.json missing 'attires' array";
        return false;
    }

    attires_.clear();
    attireIndex_.clear();
    attires_.reserve(arr->arrVal.size());
    for (const auto& item : arr->arrVal) {
        AttireDef def{};
        def.id = item.GetString("id");
        if (def.id.empty()) continue;
        def.targetCard = item.GetString("target_card");
        def.name = item.GetString("name", def.id);
        def.icon = item.GetString("icon");
        FillStringVec(item.Get("spr"), def.sprites);
        FillStringVec(item.Get("card_slot_icon"), def.cardSlotIcons);
        FillStringVec(item.Get("inner_spr"), def.innerSprites);
        if (const JsonValue* outer = item.Get("outer_spr"); outer && outer->IsArray()) {
            for (const auto& row : outer->arrVal) {
                std::vector<std::string> rowVec;
                FillStringVec(&row, rowVec);
                def.outerSprites.push_back(std::move(rowVec));
            }
        }
        def.numericId = static_cast<int>(attires_.size()) + 1;
        attireIndex_[def.id] = attires_.size();
        attires_.push_back(std::move(def));
    }
    return !attires_.empty();
}

bool ProgressionSystem::LoadCookbooks(const IFileSystem& fs, std::string* errOut) {
    std::vector<uint8_t> raw;
    if (!fs.ReadRawFile("data/cookbooks.json", raw)) {
        if (errOut) *errOut = "Cannot read data/cookbooks.json";
        return false;
    }
    JsonValue root;
    if (!ParseJsonLenient(reinterpret_cast<const char*>(raw.data()), raw.size(), root, errOut)) {
        return false;
    }
    const JsonValue* arr = root.Get("cookbooks");
    if (!arr || !arr->IsArray()) {
        if (errOut) *errOut = "cookbooks.json missing 'cookbooks' array";
        return false;
    }

    cookbooks_.clear();
    cookbookIndex_.clear();
    cookbooks_.reserve(arr->arrVal.size());
    for (const auto& item : arr->arrVal) {
        CookbookDef def{};
        def.id = item.GetString("id");
        if (def.id.empty()) continue;
        def.rank = std::clamp(item.GetInt("rank", 0), 0, 2);
        def.title = item.GetString("title", def.id);
        def.tinyDesc = item.GetString("tiny_desc");
        def.desc = item.GetString("desc");
        def.icon = item.GetInt("icon", 0);
        if (const JsonValue* mArr = item.Get("modif"); mArr && mArr->IsArray()) {
            for (const auto& m : mArr->arrVal) {
                CookbookModifEntry me{};
                FillStringVec(m.Get("card_id"), me.cardIds);
                me.modifType = m.GetString("modif_type");
                me.modifCalc = m.GetString("modif_calc");
                me.amount = m.GetFloat("amount", 0.0f);
                if (!me.modifType.empty()) {
                    def.modifs.push_back(std::move(me));
                }
            }
        }
        cookbookIndex_[def.id] = cookbooks_.size();
        cookbooks_.push_back(std::move(def));
    }
    return !cookbooks_.empty();
}

bool ProgressionSystem::LoadShopGoods(const IFileSystem& fs, std::string* errOut) {
    std::vector<uint8_t> raw;
    if (!fs.ReadRawFile("data/shop.json", raw)) {
        if (errOut) *errOut = "Cannot read data/shop.json";
        return false;
    }
    JsonValue root;
    if (!ParseJsonLenient(reinterpret_cast<const char*>(raw.data()), raw.size(), root, errOut)) {
        return false;
    }
    const JsonValue* arr = root.Get("goods");
    if (!arr || !arr->IsArray()) {
        if (errOut) *errOut = "shop.json missing 'goods' array";
        return false;
    }

    shopGoods_.clear();
    shopGoodIndex_.clear();
    shopGoods_.reserve(arr->arrVal.size());
    for (const auto& item : arr->arrVal) {
        ShopGoodDef def{};
        def.id = item.GetString("id");
        if (def.id.empty()) continue;
        def.type = item.GetString("type", "card");
        if (const JsonValue* costVal = item.Get("cost")) {
            if (costVal->IsNumber()) {
                def.cost = std::max(0, costVal->AsInt());
            } else if (costVal->IsString()) {
                def.cost = std::max(0, ParseIntSafe(costVal->strVal, 0));
            }
        }
        def.unlockItemId = item.GetString("unlock_item_id", def.id);
        def.description = item.GetString("description");
        def.displayName = item.GetString("display_name", def.id);
        def.sprite = item.GetString("spr");
        def.coinType = item.GetString("coin_type");
        def.targetShape = item.GetInt("target_shape", 0);

        if (def.sprite.empty()) {
            if (def.type == "weapon") {
                if (const WeaponDef* w = FindWeapon(def.unlockItemId)) def.sprite = w->icon;
            } else if (def.type == "gem") {
                if (const GemDef* g = FindGem(def.unlockItemId)) def.sprite = g->icon;
            } else if (def.type == "card_attire" || def.type == "player_attire") {
                if (const AttireDef* a = FindAttire(def.unlockItemId)) def.sprite = a->icon;
            } else {
                def.sprite = "spr_" + def.unlockItemId;
            }
        }

        shopGoodIndex_[def.id] = shopGoods_.size();
        shopGoods_.push_back(std::move(def));
    }
    return !shopGoods_.empty();
}

bool ProgressionSystem::LoadTasks(const IFileSystem& fs, std::string* errOut) {
    std::vector<uint8_t> raw;
    if (!fs.ReadRawFile("data/tasks.json", raw)) {
        if (errOut) *errOut = "Cannot read data/tasks.json";
        return false;
    }
    JsonValue root;
    if (!ParseJsonLenient(reinterpret_cast<const char*>(raw.data()), raw.size(), root, errOut)) {
        return false;
    }
    const JsonValue* arr = root.Get("tasks");
    if (!arr || !arr->IsArray()) {
        if (errOut) *errOut = "tasks.json missing 'tasks' array";
        return false;
    }

    tasks_.clear();
    taskIndex_.clear();
    tasks_.reserve(arr->arrVal.size());
    for (const auto& item : arr->arrVal) {
        TaskDef def{};
        def.id = item.GetString("id");
        if (def.id.empty()) continue;
        def.type = item.GetString("type", "main_task");
        def.title = item.GetString("title", def.id);
        def.desc = item.GetString("desc");
        def.singleGame = item.GetBool("single_game", false);
        def.oneshot = item.GetBool("oneshot", false);
        def.taskUnlock = item.GetString("task_unlock", "none");

        if (const JsonValue* reqArr = item.Get("requirements"); reqArr && reqArr->IsArray()) {
            def.requirements.reserve(reqArr->arrVal.size());
            for (const auto& r : reqArr->arrVal) {
                TaskRequirementDef req{};
                req.type = r.GetString("type");
                req.targetLevel = r.GetString("target_level");
                req.targetCardLevel = r.GetInt("target_card_level", 0);
                req.limitCardType = r.GetString("limit_card_type");
                req.cardLevelLimit = r.GetInt("card_level_limit", 16);
                req.cardShapeLimit = r.GetInt("card_shape_limit", 2);
                req.cardSkillLimit = r.GetInt("card_skill_limit", 8);
                req.desc = r.GetString("desc");
                req.require = r.GetInt("require", 1);
                def.requirements.push_back(std::move(req));
            }
        }

        if (const JsonValue* rewArr = item.Get("rewards"); rewArr && rewArr->IsArray()) {
            def.rewards.reserve(rewArr->arrVal.size());
            for (const auto& rw : rewArr->arrVal) {
                TaskRewardDef rew{};
                rew.type = rw.GetString("type");
                rew.itemId = rw.GetString("item_id");
                rew.amount = rw.GetInt("amount", 0);
                def.rewards.push_back(std::move(rew));
            }
        }

        taskIndex_[def.id] = tasks_.size();
        tasks_.push_back(std::move(def));
    }
    return !tasks_.empty();
}

bool ProgressionSystem::LoadInfoIsland(const IFileSystem& fs, std::string* errOut) {
    std::vector<uint8_t> raw;
    if (!fs.ReadRawFile("data/info_island.json", raw)) {
        if (errOut) *errOut = "Cannot read data/info_island.json";
        return false;
    }
    JsonValue root;
    if (!ParseJsonLenient(reinterpret_cast<const char*>(raw.data()), raw.size(), root, errOut)) {
        return false;
    }

    infoCards_.clear();
    if (const JsonValue* cardsObj = root.Get("cards"); cardsObj && cardsObj->IsObject()) {
        for (const auto& kv : cardsObj->objVal) {
            if (kv.second.IsString()) {
                infoCards_[kv.first] = kv.second.strVal;
            }
        }
    }

    infoLevels_.clear();
    if (const JsonValue* lvlsObj = root.Get("levels"); lvlsObj && lvlsObj->IsObject()) {
        for (const auto& kv : lvlsObj->objVal) {
            if (!kv.second.IsObject()) continue;
            InfoIslandLevelEntry entry{};
            entry.id = kv.first;
            entry.name = kv.second.GetString("name", kv.first);
            entry.icon = kv.second.GetString("icon", "spr_levelselect_button");
            entry.sprite = kv.second.GetString("spr");
            entry.description = kv.second.GetString("description");
            entry.spriteIndex = kv.second.GetInt("spr_index", 0);
            infoLevels_[entry.id] = std::move(entry);
        }
    } else if (lvlsObj && lvlsObj->IsArray()) {
        for (const auto& lv : lvlsObj->arrVal) {
            InfoIslandLevelEntry entry{};
            entry.id = lv.GetString("id");
            if (entry.id.empty()) continue;
            entry.name = lv.GetString("name", entry.id);
            entry.icon = lv.GetString("icon", "spr_levelselect_button");
            entry.sprite = lv.GetString("spr");
            entry.description = lv.GetString("description");
            entry.spriteIndex = lv.GetInt("spr_index", 0);
            infoLevels_[entry.id] = std::move(entry);
        }
    }

    infoEnemies_.clear();
    if (const JsonValue* enemiesObj = root.Get("enemies"); enemiesObj && enemiesObj->IsObject()) {
        for (const auto& kv : enemiesObj->objVal) {
            if (kv.second.IsString()) {
                infoEnemies_[kv.first] = kv.second.strVal;
            }
        }
    }

    if (infoCards_.empty() || infoLevels_.empty() || infoEnemies_.empty()) {
        if (errOut) *errOut = "info_island.json missing cards/levels/enemies entries";
        return false;
    }
    return true;
}

bool ProgressionSystem::LoadMapProgressionAndLevelDrops(
    const IFileSystem& fs,
    const DataCatalog& catalog,
    std::string* errOut
) {
    (void)catalog;
    mapNodes_.clear();
    std::vector<uint8_t> raw;
    if (!fs.ReadRawFile("data/maps.json", raw)) {
        if (errOut) *errOut = "Cannot read data/maps.json";
        return false;
    }
    JsonValue root;
    if (!ParseJsonLenient(reinterpret_cast<const char*>(raw.data()), raw.size(), root, errOut)) {
        return false;
    }
    const JsonValue* mapsArr = root.Get("maps");
    if (!mapsArr || !mapsArr->IsArray()) {
        if (errOut) *errOut = "maps.json missing 'maps' array";
        return false;
    }

    std::vector<uint8_t> lvlBytes;
    std::string slice;
    for (const auto& mVal : mapsArr->arrVal) {
        const std::string mapId = mVal.GetString("id");
        const JsonValue* lvls = mVal.Get("levels_data");
        if (!lvls || !lvls->IsArray()) continue;

        for (const auto& lv : lvls->arrVal) {
            const std::string lid = lv.GetString("id");
            if (lid.empty()) continue;

            MapNodeMeta meta{};
            auto existingIt = mapNodes_.find(lid);
            if (existingIt != mapNodes_.end()) {
                meta = existingIt->second;
            } else {
                meta.mapId = mapId;
                meta.levelId = lid;
                meta.playerLevelRequire = lv.GetInt("player_level_require", 1);
            }

            if (const JsonValue* preReq = lv.Get("pre_level_require")) {
                std::vector<std::string> reqs;
                FillStringVec(preReq, reqs);
                for (const auto& r : reqs) {
                    if (r != "none" && std::find(meta.preLevelRequires.begin(), meta.preLevelRequires.end(), r) == meta.preLevelRequires.end()) {
                        meta.preLevelRequires.push_back(r);
                    }
                }
            }
            const std::string preSingle = lv.GetString("pre_level");
            if (!preSingle.empty() && preSingle != "none") {
                if (std::find(meta.preLevelRequires.begin(), meta.preLevelRequires.end(), preSingle) == meta.preLevelRequires.end()) {
                    meta.preLevelRequires.push_back(preSingle);
                }
            }

            if (const JsonValue* rewArr = lv.Get("rewards"); rewArr && rewArr->IsArray()) {
                for (const auto& rw : rewArr->arrVal) {
                    const std::string cid = rw.GetString("card_id");
                    const int tShape = rw.GetInt("target_shape", 1);
                    if (!cid.empty()) {
                        meta.shapeRewards.push_back({cid, std::clamp(tShape, 0, kMaxCardShapeIndex)});
                    }
                }
            }

            const std::string levelFile = lv.GetString("level_file");
            if (!meta.hasParsedDropTable && !levelFile.empty() && lid != "camp_shop" && lid != "camp_port") {
                lvlBytes.clear();
                if (fs.ReadRawFile("data/level_data/" + levelFile, lvlBytes) &&
                    ExtractRewardsJsonSlice(lvlBytes.data(), lvlBytes.size(), slice)) {
                    JsonValue rewRoot;
                    if (ParseJsonLenient(slice, rewRoot) && rewRoot.IsArray() && !rewRoot.arrVal.empty()) {
                        ParseLevelDropEntry(rewRoot.arrVal[0], meta.repeatDrops);
                        if (rewRoot.arrVal.size() >= 2) {
                            ParseLevelDropEntry(rewRoot.arrVal[1], meta.firstClearDrops);
                        } else {
                            meta.firstClearDrops = meta.repeatDrops;
                        }
                        meta.hasParsedDropTable = true;
                    }
                }
            }

            mapNodes_[lid] = std::move(meta);
        }
    }
    return true;
}

// ============================================================================
// Table Lookup Accessors
// ============================================================================

const WeaponDef* ProgressionSystem::FindWeapon(const std::string& id) const {
    auto it = weaponIndex_.find(id);
    return it != weaponIndex_.end() ? &weapons_[it->second] : nullptr;
}

const WeaponDef* ProgressionSystem::FindWeaponByNumericId(int numericId) const {
    if (numericId <= 0 || numericId > static_cast<int>(weapons_.size())) return nullptr;
    return &weapons_[static_cast<size_t>(numericId - 1)];
}

const GemDef* ProgressionSystem::FindGem(const std::string& id) const {
    auto it = gemIndex_.find(id);
    return it != gemIndex_.end() ? &gems_[it->second] : nullptr;
}

const GemDef* ProgressionSystem::FindGemByNumericId(int numericId) const {
    if (numericId <= 0 || numericId > static_cast<int>(gems_.size())) return nullptr;
    return &gems_[static_cast<size_t>(numericId - 1)];
}

const AttireDef* ProgressionSystem::FindAttire(const std::string& id) const {
    auto it = attireIndex_.find(id);
    return it != attireIndex_.end() ? &attires_[it->second] : nullptr;
}

const AttireDef* ProgressionSystem::FindAttireByNumericId(int numericId) const {
    if (numericId <= 0 || numericId > static_cast<int>(attires_.size())) return nullptr;
    return &attires_[static_cast<size_t>(numericId - 1)];
}

const CookbookDef* ProgressionSystem::FindCookbook(const std::string& id) const {
    auto it = cookbookIndex_.find(id);
    return it != cookbookIndex_.end() ? &cookbooks_[it->second] : nullptr;
}

const ShopGoodDef* ProgressionSystem::FindShopGood(const std::string& id) const {
    auto it = shopGoodIndex_.find(id);
    return it != shopGoodIndex_.end() ? &shopGoods_[it->second] : nullptr;
}

const TaskDef* ProgressionSystem::FindTask(const std::string& id) const {
    auto it = taskIndex_.find(id);
    return it != taskIndex_.end() ? &tasks_[it->second] : nullptr;
}

const MaterialDef* ProgressionSystem::FindMaterial(const std::string& id) const {
    auto it = materialIndex_.find(id);
    return it != materialIndex_.end() ? &materials_[it->second] : nullptr;
}

const CardCraftRule* ProgressionSystem::GetCardUpgradeRule(int targetStar) const {
    if (targetStar < 1 || targetStar > kMaxCardStarLevel) return nullptr;
    return &cardCraftRules_[static_cast<size_t>(targetStar)];
}

const GemCraftRule* ProgressionSystem::GetGemUpgradeRule(int targetLevel) const {
    if (targetLevel < 1 || targetLevel > 15) return nullptr;
    return &gemCraftRules_[static_cast<size_t>(targetLevel)];
}

const MapNodeMeta* ProgressionSystem::FindMapNodeMeta(const std::string& levelId) const {
    auto it = mapNodes_.find(levelId);
    return it != mapNodes_.end() ? &it->second : nullptr;
}

std::string ProgressionSystem::GetCardInfoDescription(const std::string& cardId) const {
    auto it = infoCards_.find(cardId);
    return it != infoCards_.end() ? it->second : "";
}

const InfoIslandLevelEntry* ProgressionSystem::FindLevelInfo(const std::string& levelId) const {
    auto it = infoLevels_.find(levelId);
    return it != infoLevels_.end() ? &it->second : nullptr;
}

std::string ProgressionSystem::GetEnemyInfoDescription(const std::string& enemyId) const {
    auto it = infoEnemies_.find(enemyId);
    return it != infoEnemies_.end() ? it->second : "";
}

std::string ProgressionSystem::GetCardUnlockLocation(const std::string& cardId) const {
    struct UnlockEntry {
        const char* cardId;
        const char* location;
    };
    static const UnlockEntry kUnlockTable[] = {
        {"ice_long_bao", "色拉岛（陆）"},
        {"wooden_plate", "色拉岛（陆）"},
        {"coffee_cup", "色拉岛（水）"},
        {"goblet_lamp", "色拉岛（水）"},
        {"salad_pult", "色拉岛（水）"},
        {"coke_bomb", "曲奇岛"},
        {"double_long_bao", "曲奇岛"},
        {"mouse_clip", "曲奇岛"},
        {"chocolate_bread", "慕斯岛"},
        {"coffee_pot", "慕斯岛"},
        {"ice_bucket_bomb", "香槟岛（陆）"},
        {"stinky_tofu_pult", "香槟岛（陆）"},
        {"water_tea_cup", "香槟岛（陆）"},
        {"brazier", "香槟岛（水）"},
        {"cat_box", "香槟岛（水）"},
        {"kettle_bomb", "香槟岛（水）"},
        {"triple_wine_rack", "香槟岛（水）"},
        {"coffee_grounds", "神殿"},
        {"wine_bottle_bomb", "神殿"},
        {"wooden_cork", "神殿"},
        {"double_water_pipe", "布丁岛（日）"},
        {"melon_shield", "布丁岛（日）"},
        {"sausage", "布丁岛（夜）"},
        {"steel_wool", "布丁岛（夜）"},
        {"fishbone", "可可岛（日）"},
        {"hamburger", "可可岛（日）"},
        {"oil_lamp", "可可岛（夜）"},
        {"ventilation_fan", "咖喱岛（日）"},
        {"egg_boiler_pult", "咖喱岛（夜）"},
        {"chocolate_pult", "深渊岛"},
        {"sugar_ball_pult", "星渊岛"},
        {"double_ice_long_bao", "芥末小屋（日）"},
        {"cat_chest", "芥末小屋（夜）"},
        {"cherry_pudding", "薄荷海滩（日）"},
        {"skewer_bomb", "芝士城堡"},
        {"triple_ice_long_bao", "炭烧雨林（日）"},
        {"triple_long_bao", "炭烧雨林（日）"},
        {"hotdog_cannon", "炭烧雨林（夜）"},
        {"oden_pot", "抹茶庄园（日）"},
        {"whisky_bomb", "抹茶庄园（夜）"},
        {"cotton_candy", "玛奇朵港"},
        {"pizza_oven", "吉拉朵港"},
        {"pineapple_explosive_bread", "棉花糖天空（日）"},
        {"ice_cream", "棉花糖天空（夜）"},
        {"lightning_baguette", "雪顶火山"},
        {"xinjiang_fried_noodles", "茴香竹筏（日）"},
        {"king_long_bao", "茴香竹筏（夜）"},
        {"king_triple_long_bao", "孜然断桥（日）"},
        {"chili_powder", "月桂天空（日）"},
        {"tang_hu_lu", "月桂天空（夜）"},
        {"beef_hotpot", "花椒浮岛（日）"},
        {"spicy_pot", "花椒浮岛（夜）"},
        {"pan_fried_bun", "丁香彩虹（日）"},
        {"soda_bubble", "金枪鱼洋流"},
        {"coal_starfish", "珊瑚洋流（夜）"},
        {"horseshoe_crab_bread", "北极贝湍流"},
        {"curry_lobster_cannon", "海葵洋流（日）"},
        {"sugar_roxburghii", "戚风营地（日）"},
        {"nut_frier", "冰啤酒吧（日）"},
        {"parsnip_salad", "芦荟沙丘（日）"},
        {"fruit_tart", "沙棘绿洲"},
        {"cactus_sashimi", "仙人掌盆地（夜）"},
        {"roast_lizard_pult", "鱼骨沙漠（日）"},
    };
    for (const auto& entry : kUnlockTable) {
        if (cardId == entry.cardId) return entry.location;
    }
    return "商店购买";
}

std::string ProgressionSystem::GetInfoIslandRewardLevelId(const std::string& infoLevelId) const {
    if (infoLevelId == "kernel_waterfall") return "hazelnut_waterfall";
    if (infoLevelId == "grape_jungle") return "blueberry_jungle";
    if (infoLevelId == "milkshake_base") return "sundae_base";
    return infoLevelId;
}

std::vector<std::string> ProgressionSystem::GetInfoIslandLevelRewardLines(const std::string& infoLevelId) const {
    std::vector<std::string> lines;
    const std::string rewardLevelId = GetInfoIslandRewardLevelId(infoLevelId);
    const MapNodeMeta* meta = FindMapNodeMeta(rewardLevelId);
    if (!meta || !meta->hasParsedDropTable) return lines;

    const LevelDropTable& drops = meta->firstClearDrops;
    lines.reserve(7);
    lines.push_back("金币（" + std::to_string(drops.gold) + "）");
    lines.push_back("技能：" + std::to_string(drops.skillLevelUnlock) + "级");

    std::string itemText;
    for (const auto& kv : drops.items) {
        const MaterialDef* md = FindMaterial(kv.first);
        const std::string itemName = md ? md->name : kv.first;
        itemText += itemName + "（" + std::to_string(kv.second) + "） ";
    }
    if (!itemText.empty()) lines.push_back(itemText);

    lines.push_back("等级：" + std::to_string(drops.playerLevelUnlock) + "级");

    std::string cardText;
    for (const auto& cid : drops.cardUnlocks) {
        auto it = cardDisplayNames_.find(cid);
        cardText += (it != cardDisplayNames_.end() ? it->second : cid) + " ";
    }
    lines.push_back("卡片解锁：" + cardText);

    std::string weaponText;
    for (const auto& wid : drops.weaponUnlocks) {
        const WeaponDef* wd = FindWeapon(wid);
        weaponText += (wd ? wd->name : wid) + " ";
    }
    lines.push_back("武器解锁：" + weaponText);

    std::string gemText;
    for (const auto& gid : drops.gemUnlocks) {
        const GemDef* gd = FindGem(gid);
        gemText += (gd ? gd->name : gid) + " ";
    }
    lines.push_back("宝石解锁：" + gemText);
    return lines;
}

std::vector<std::string> ProgressionSystem::GetGemStatLines(
    const SaveData& save,
    const std::string& gemId,
    int level
) const {
    std::vector<std::string> out;
    const GemDef* gem = FindGem(gemId);
    if (!gem) return out;

    const int lv = std::max(0, level);
    if (gemId == "attack_gem" || gemId == "gale_gem" || gemId == "power_gem") {
        out.push_back("属性由对应武器决定");
        const std::string weaponId = GetEquippedWeaponInSlot(save, gem->slot);
        if (weaponId.empty()) return out;
        const WeaponDef* weapon = FindWeapon(weaponId);
        if (!weapon) return out;

        std::string weaponName = weapon->name;
        const char* kSuffixes[2] = {"（主武器）", "（超级武器）"};
        for (const char* suffix : kSuffixes) {
            const std::string suf(suffix);
            size_t pos = weaponName.find(suf);
            while (pos != std::string::npos) {
                weaponName.erase(pos, suf.size());
                pos = weaponName.find(suf);
            }
        }
        out.push_back("当前武器：" + weaponName);

        if (gemId == "gale_gem") {
            if (!weapon->cycleImpact.empty()) {
                const int idx = std::clamp(lv, 0, static_cast<int>(weapon->cycleImpact.size()) - 1);
                const double seconds = static_cast<double>(weapon->cycleImpact[static_cast<size_t>(idx)]) / 60.0;
                out.push_back("攻击间隔：" + GemStatNumber(seconds) + "秒");
            }
        } else {
            if (!weapon->atkImpact.empty()) {
                const int idx = std::clamp(lv, 0, static_cast<int>(weapon->atkImpact.size()) - 1);
                const double atk = static_cast<double>(weapon->atkImpact[static_cast<size_t>(idx)]);
                out.push_back("攻击力：" + GemStatNumber(atk));
            }
        }
        return out;
    }

    auto pickFloat = [lv](const std::vector<float>& vec, bool& has) -> double {
        if (vec.empty()) {
            has = false;
            return 0.0;
        }
        has = true;
        const int idx = std::clamp(lv, 0, static_cast<int>(vec.size()) - 1);
        return static_cast<double>(vec[static_cast<size_t>(idx)]);
    };
    auto pickInt = [lv](const std::vector<int>& vec, bool& has) -> double {
        if (vec.empty()) {
            has = false;
            return 0.0;
        }
        has = true;
        const int idx = std::clamp(lv, 0, static_cast<int>(vec.size()) - 1);
        return static_cast<double>(vec[static_cast<size_t>(idx)]);
    };

    for (const std::string& key : GemStatFieldKeys(gemId)) {
        bool has = false;
        double value = 0.0;
        if (key == "range") value = pickInt(gem->range, has);
        else if (key == "cooldown") value = pickFloat(gem->cooldown, has);
        else if (key == "star_amount") value = pickInt(gem->starAmount, has);
        else if (key == "max_time") value = pickFloat(gem->maxTime, has);
        else if (key == "flame_value") value = pickInt(gem->flameValue, has);
        else if (key == "flame_amount") value = pickInt(gem->flameAmount, has);
        else if (key == "value") value = pickInt(gem->value, has);
        else if (key == "ice_time") value = pickFloat(gem->iceTime, has);
        else if (key == "cycle") value = pickInt(gem->cycle, has);
        else if (key == "atk") value = pickFloat(gem->atk, has);
        else if (key == "max_hp_increase") value = pickFloat(gem->maxHpIncrease, has);
        else if (key == "atk_ratio") value = pickFloat(gem->atkRatio, has);
        else if (key == "first_cooldown") { has = true; value = gem->firstCooldown; }
        else if (key == "hp_increase") { has = true; value = gem->hpIncrease; }
        else if (key == "first_produce_delay") { has = true; value = gem->firstProduceDelay; }
        if (!has) continue;

        double shown = value;
        if (key == "atk_ratio") shown *= 100.0;
        out.push_back(GemStatLabel(key) + "：" + GemStatNumber(shown) + GemStatUnit(key));
    }
    return out;
}

// ============================================================================
// 2. Save State Normalization & Full Sandbox Showcase Unlock
// ============================================================================

void ProgressionSystem::EnsureStarterUnlocks(SaveData& save, const DataCatalog& catalog) const {
    if (save.version < 1.9) save.version = 1.9;
    if (save.playerLevel < 1) save.playerLevel = 1;
    if (save.playerExp < 0) save.playerExp = 0;
    if (save.gold < 0) save.gold = 0;
    if (save.campCurrency < 0) save.campCurrency = 0;
    save.maxSkillLevel = std::clamp(save.maxSkillLevel, 0, 8);

    // Ensure upstream reset_file baseline metadata defaults without granting free resources.
    if (save.pcMeta.find("pc_item_shovel") == save.pcMeta.end()) {
        save.pcMeta["pc_item_shovel"] = "normal";
    }
    if (save.pcMeta.find("pc_item_max_card_level") == save.pcMeta.end()) {
        save.pcMeta["pc_item_max_card_level"] = "0";
    }
    if (save.pcMeta.find("pc_item_max_gem_level") == save.pcMeta.end()) {
        save.pcMeta["pc_item_max_gem_level"] = "0";
    }
    if (save.pcMeta.find("pc_player_name") == save.pcMeta.end()) {
        save.pcMeta["pc_player_name"] = "Player";
    }
    if (save.pcMeta.find("pc_player_total_time") == save.pcMeta.end()) {
        save.pcMeta["pc_player_total_time"] = "0";
    }
    if (save.pcMeta.find("pc_player_crown_version") == save.pcMeta.end()) {
        save.pcMeta["pc_player_crown_version"] = "0.0.0";
    }
    if (save.pcMeta.find("pc_difficulty") == save.pcMeta.end()) {
        save.pcMeta["pc_difficulty"] = "1";
    }
    if (save.pcMeta.find("cfg_ui_anim") == save.pcMeta.end() &&
        save.pcMeta.find("cfg_anim_level") != save.pcMeta.end()) {
        save.pcMeta["cfg_ui_anim"] = save.pcMeta["cfg_anim_level"];
    }

    // Core starter cards from reset_file in upstream load_file.gml (4 cards at 0★, 0 shape, 0 skill)
    const char* kStarterCards[] = {"small_fire", "toast_bread", "xiao_long_bao", "flour_sack"};
    for (const char* cid : kStarterCards) {
        if (catalog.GetCards().empty() || catalog.FindCard(cid) != nullptr) {
            UnlockCard(save, cid, catalog, 0, 0);
        }
    }

    // Normalize owned card bounds while preserving historical maxStar & maxShape across down-tuning.
    for (auto& oc : save.cards) {
        oc.star = std::clamp(oc.star, 0, kMaxCardStarLevel);
        int metaMaxStar = 0;
        if (auto it = save.pcMeta.find("pc_card_max_level:" + oc.id); it != save.pcMeta.end()) {
            metaMaxStar = ParseIntSafe(it->second, 0);
        }
        const int matMaxStar = GetMapInt(save.materials, "unlocked_star:" + oc.id, 0);
        const int effMaxStar = std::clamp(std::max({oc.star, metaMaxStar, matMaxStar}), 0, kMaxCardStarLevel);
        save.materials["unlocked_star:" + oc.id] = effMaxStar;
        save.pcMeta["pc_card_max_level:" + oc.id] = std::to_string(effMaxStar);

        int maxAllowedShape = kMaxCardShapeIndex;
        if (const CardDef* cd = catalog.FindCard(oc.id)) {
            maxAllowedShape = cd->shapes.empty() ? 0 : static_cast<int>(cd->shapes.size()) - 1;
        }
        const int pendingUnlockedShape = GetMapInt(save.materials, "unlocked_shape:" + oc.id, 0);
        oc.maxShape = std::clamp(std::max({oc.maxShape, oc.shape, pendingUnlockedShape}), 0, maxAllowedShape);
        oc.shape = std::clamp(oc.shape, 0, oc.maxShape);
        save.materials["unlocked_shape:" + oc.id] = oc.maxShape;
        oc.skill = std::clamp(oc.skill, 0, 8);
        if (oc.gemId < 0 || (!gems_.empty() && oc.gemId > static_cast<int>(gems_.size()))) oc.gemId = 0;
        if (oc.attireId < 0 || (!attires_.empty() && oc.attireId > static_cast<int>(attires_.size()))) oc.attireId = 0;
    }

    // Starter weapon (long_bao_gun) — do not force-equip if player explicitly unequipped main_weapon (= 0).
    if (FindWeapon("long_bao_gun") != nullptr || weapons_.empty()) {
        save.settings["weapon:long_bao_gun"] = true;
        if (save.equippedWeapon.empty() &&
            save.materials.find("equip_slot:main_weapon") == save.materials.end()) {
            save.equippedWeapon = "long_bao_gun";
            if (const WeaponDef* w = FindWeapon("long_bao_gun")) {
                save.materials["equip_slot:main_weapon"] = w->numericId;
            }
        }
    }

    // Starter deck slots (always persist max_deck_slots = 5 on fresh save).
    const int curMaxSlots = GetMaxDeckSlots(save);
    const int minSlots = std::max(kDefaultMaxDeckSlots, static_cast<int>(save.activeDeck.size()));
    if (save.materials.find("max_deck_slots") == save.materials.end() || curMaxSlots < minSlots) {
        SetMaxDeckSlots(save, std::min(std::max(curMaxSlots, minSlots), kAbsoluteMaxDeckSlots));
    }

    // Populate starter active deck if empty
    if (save.activeDeck.empty()) {
        const int cap = GetMaxDeckSlots(save);
        for (const auto& oc : save.cards) {
            if (static_cast<int>(save.activeDeck.size()) >= cap) break;
            save.activeDeck.push_back(oc.id);
        }
    }

    // Starter task chain heads from load_file.gml reset_file (5 starter tasks at Lv.1;
    // chapter task heads unlock at Lv.20 / Lv.36 per obj_map_manager/Create_0.gml).
    const char* kStarterTasks[] = {
        "main_level_0",
        "card_upgrade_1",
        "flame_save_1",
        "perfect_challenge_1",
        "hardcore_challenge_1",
    };
    for (const char* tid : kStarterTasks) {
        if (tasks_.empty() || FindTask(tid) != nullptr) {
            save.settings["task_unlocked:" + std::string(tid)] = true;
        }
    }
    SyncLevelGatedTaskHeads(save, tasks_);
}

void ProgressionSystem::UnlockAllShowcase(SaveData& save, const DataCatalog& catalog) const {
    EnsureStarterUnlocks(save, catalog);

    save.playerLevel = std::max(save.playerLevel, kMaxPlayerLevel);
    save.gold = std::max(save.gold, 999999);
    save.campCurrency = std::max(save.campCurrency, 999);
    SetMaxDeckSlots(save, kAbsoluteMaxDeckSlots);

    // Unlock & max all 84 cards (star 16 + max evolution shape)
    for (const auto& cd : catalog.GetCards()) {
        const int maxSh = cd.shapes.empty() ? 0 : static_cast<int>(cd.shapes.size()) - 1;
        UnlockCard(save, cd.id, catalog, kMaxCardStarLevel, maxSh);
        if (OwnedCardSave* oc = FindOwnedCardMutable(save, cd.id)) {
            oc->star = kMaxCardStarLevel;
            oc->maxShape = maxSh;
            oc->shape = maxSh;
        }
    }

    // Unlock all 8 world maps & all 157 map level nodes
    for (const auto& wm : catalog.GetMaps()) {
        for (const auto& lv : wm.levels) {
            if (!lv.id.empty() && lv.id != "camp_shop" && lv.id != "camp_port") {
                save.clearedLevels[lv.id] = std::max(1, save.clearedLevels[lv.id]);
            }
        }
    }

    // Unlock all 18 weapons, all 18 gems at max level, and all 26 attires
    for (const auto& w : weapons_) {
        UnlockWeapon(save, w.id);
    }
    for (const auto& g : gems_) {
        UnlockGem(save, g.id, g.maxLevel);
        AddGemStock(save, g.id, 1, 9);
    }
    for (const auto& a : attires_) {
        UnlockAttire(save, a.id);
    }

    // Abundant materials & cookbook slot fragments
    for (const auto& m : materials_) {
        const int targetAmt = (m.id.find("cookbook_fragment") != std::string::npos) ? 3 : 9999;
        if (GetMaterialCount(save, m.id) < targetAmt) {
            save.materials[m.id] = targetAmt;
        }
    }

    // Unlock all task entries for inspection
    for (const auto& t : tasks_) {
        save.settings["task_unlocked:" + t.id] = true;
    }

    // Sandbox showcase: full skill cap and elite mode for every owned card
    save.maxSkillLevel = 8;
    save.eliteUnlocked = true;
    for (auto& oc : save.cards) {
        oc.skill = 8;
        save.materials["pc_card_skill:" + oc.id] = 8;
    }

    save.settings["showcase_sandbox"] = true;
}

bool ProgressionSystem::IsShowcaseUnlocked(const SaveData& save, const DataCatalog& catalog) const {
    if (GetSettingFlag(save, "showcase_sandbox")) return true;
    if (!catalog.GetCards().empty() && save.cards.size() >= catalog.GetCards().size()) {
        return true;
    }
    return false;
}

// ============================================================================
// 3. Card Ownership, Star Upgrade (0..16) & Shape Evolution (0..2)
// ============================================================================

const OwnedCardSave* ProgressionSystem::FindOwnedCard(const SaveData& save, const std::string& cardId) const {
    for (const auto& c : save.cards) {
        if (c.id == cardId) return &c;
    }
    return nullptr;
}

OwnedCardSave* ProgressionSystem::FindOwnedCardMutable(SaveData& save, const std::string& cardId) const {
    for (auto& c : save.cards) {
        if (c.id == cardId) return &c;
    }
    return nullptr;
}

bool ProgressionSystem::UnlockCard(
    SaveData& save,
    const std::string& cardId,
    const DataCatalog& catalog,
    int initialStar,
    int initialMaxShape
) const {
    if (cardId.empty()) return false;
    int maxAllowedShape = kMaxCardShapeIndex;
    if (!catalog.GetCards().empty()) {
        const CardDef* cd = catalog.FindCard(cardId);
        if (!cd) return false;
        maxAllowedShape = cd->shapes.empty() ? 0 : static_cast<int>(cd->shapes.size()) - 1;
    }

    const int pendingShape = GetMapInt(save.materials, "unlocked_shape:" + cardId, 0);
    const int clampedStar = std::clamp(initialStar, 0, kMaxCardStarLevel);
    const int clampedMaxShape = std::clamp(std::max(initialMaxShape, pendingShape), 0, maxAllowedShape);
    const int defaultSkill = std::clamp(save.maxSkillLevel, 0, 8);

    if (OwnedCardSave* existing = FindOwnedCardMutable(save, cardId)) {
        bool changed = false;
        const int prevMaxStar = GetCardMaxStar(save, cardId);
        if (clampedStar > existing->star) {
            existing->star = clampedStar;
            changed = true;
        }
        const int nextMaxStar = std::max({prevMaxStar, existing->star, clampedStar});
        save.materials["unlocked_star:" + cardId] = nextMaxStar;
        save.pcMeta["pc_card_max_level:" + cardId] = std::to_string(nextMaxStar);
        if (clampedMaxShape > existing->maxShape) {
            existing->maxShape = clampedMaxShape;
            save.materials["unlocked_shape:" + cardId] = clampedMaxShape;
            changed = true;
        }
        return changed;
    }

    OwnedCardSave oc{};
    oc.id = cardId;
    oc.star = clampedStar;
    oc.maxShape = clampedMaxShape;
    oc.shape = clampedMaxShape;
    oc.skill = defaultSkill;
    save.materials["unlocked_star:" + cardId] = clampedStar;
    save.pcMeta["pc_card_max_level:" + cardId] = std::to_string(clampedStar);
    save.materials["unlocked_shape:" + cardId] = clampedMaxShape;
    save.materials["pc_card_skill:" + cardId] = defaultSkill;
    save.cards.push_back(std::move(oc));
    return true;
}

int ProgressionSystem::GetCardMaxStar(const SaveData& save, const std::string& cardId) const {
    const OwnedCardSave* owned = FindOwnedCard(save, cardId);
    if (!owned) return 0;
    int metaMax = 0;
    if (auto it = save.pcMeta.find("pc_card_max_level:" + cardId); it != save.pcMeta.end()) {
        metaMax = ParseIntSafe(it->second, 0);
    }
    const int matMax = GetMapInt(save.materials, "unlocked_star:" + cardId, 0);
    return std::clamp(std::max({owned->star, metaMax, matMax}), 0, kMaxCardStarLevel);
}

bool ProgressionSystem::SetCardStar(
    SaveData& save,
    const std::string& cardId,
    int targetStar,
    const DataCatalog& catalog
) const {
    if (cardId.empty() || targetStar < 0) return false;
    if (!catalog.GetCards().empty() && catalog.FindCard(cardId) == nullptr) return false;
    OwnedCardSave* owned = FindOwnedCardMutable(save, cardId);
    if (!owned) return false;
    const int maxUnlockedStar = GetSettingFlag(save, "showcase_sandbox")
        ? kMaxCardStarLevel
        : GetCardMaxStar(save, cardId);
    if (targetStar > maxUnlockedStar) return false;
    save.materials["unlocked_star:" + cardId] = maxUnlockedStar;
    save.pcMeta["pc_card_max_level:" + cardId] = std::to_string(maxUnlockedStar);
    owned->star = targetStar;
    return true;
}

bool ProgressionSystem::SetCardShape(
    SaveData& save,
    const std::string& cardId,
    int targetShape,
    const DataCatalog& catalog
) const {
    if (cardId.empty() || targetShape < 0 || targetShape > kMaxCardShapeIndex) return false;
    int maxAllowedShape = kMaxCardShapeIndex;
    if (!catalog.GetCards().empty()) {
        const CardDef* cd = catalog.FindCard(cardId);
        if (!cd) return false;
        maxAllowedShape = cd->shapes.empty() ? 0 : static_cast<int>(cd->shapes.size()) - 1;
    } else if (auto it = cardMaxShapeByCatalog_.find(cardId); it != cardMaxShapeByCatalog_.end()) {
        maxAllowedShape = it->second;
    }
    OwnedCardSave* owned = FindOwnedCardMutable(save, cardId);
    if (!owned) return false;
    const int maxUnlockedShape = GetSettingFlag(save, "showcase_sandbox")
        ? maxAllowedShape
        : std::min(maxAllowedShape, owned->maxShape);
    if (targetShape > maxUnlockedShape) return false;
    owned->shape = targetShape;
    return true;
}

int ProgressionSystem::GetMaxCardStarAllowed(const SaveData& save) const {
    if (GetSettingFlag(save, "showcase_sandbox")) return kMaxCardStarLevel;
    auto matIt = save.materials.find("max_card_level");
    if (matIt != save.materials.end()) {
        return std::clamp(matIt->second, 0, kMaxCardStarLevel);
    }
    auto metaIt = save.pcMeta.find("pc_item_max_card_level");
    if (metaIt != save.pcMeta.end() && !metaIt->second.empty()) {
        const int cap = ParseIntSafe(metaIt->second, 0);
        if (cap > 0) {
            return std::clamp(cap, 1, kMaxCardStarLevel);
        }
    }
    // Upstream obj_craft_confirm_btn/Mouse_4.gml:13 allows deterministic crafting 0..16
    // when unlocked_items.max_card_level is at reset_file default 0 (gated by spices + clovers + gold).
    return kMaxCardStarLevel;
}

int ProgressionSystem::GetMaxGemLevelAllowed(const SaveData& save) const {
    if (GetSettingFlag(save, "showcase_sandbox")) return 15;
    auto matIt = save.materials.find("max_gem_level");
    if (matIt != save.materials.end()) {
        return std::clamp(matIt->second, 0, 15);
    }
    auto metaIt = save.pcMeta.find("pc_item_max_gem_level");
    if (metaIt != save.pcMeta.end() && !metaIt->second.empty()) {
        const int cap = ParseIntSafe(metaIt->second, 0);
        if (cap > 0) {
            return std::clamp(cap, 1, 15);
        }
    }
    // Upstream obj_craft_confirm_btn/Mouse_4.gml:84 allows deterministic gem crafting up to
    // gem->maxLevel (10 or 15) when unlocked_items.max_gem_level is at reset_file default 0.
    return 15;
}

int ProgressionSystem::GetUpgradeCardGoldCost(int targetStar) const {
    const CardCraftRule* rule = GetCardUpgradeRule(targetStar);
    return rule ? rule->goldAmount : 0;
}

bool ProgressionSystem::CanUpgradeCardStar(
    const SaveData& save,
    const std::string& cardId,
    const DataCatalog& catalog,
    bool requireMaterials
) const {
    if (cardId == "magic_chicken") return false;
    if (!catalog.GetCards().empty() && catalog.FindCard(cardId) == nullptr) return false;
    const OwnedCardSave* owned = FindOwnedCard(save, cardId);
    if (!owned) return false;
    const int curMaxStar = GetCardMaxStar(save, cardId);
    const int maxStarAllowed = GetMaxCardStarAllowed(save);
    if (curMaxStar >= kMaxCardStarLevel || curMaxStar >= maxStarAllowed) return false;

    const CardCraftRule* rule = GetCardUpgradeRule(curMaxStar + 1);
    if (!rule) return false;
    if (save.gold < rule->goldAmount) return false;

    if (requireMaterials) {
        const char* kSpiceOrder[] = {"natural_spices", "secret_spices", "royal_spices"};
        int startSpice = 0;
        for (int i = 0; i < 3; ++i) {
            if (rule->spicesRequire == kSpiceOrder[i]) {
                startSpice = i;
                break;
            }
        }
        int availSpices = 0;
        for (int i = startSpice; i < 3; ++i) {
            availSpices += GetMaterialCount(save, kSpiceOrder[i]);
        }
        if (availSpices < rule->spicesAmount) return false;

        if (rule->cloverRequire != "none" && rule->cloverAmount > 0) {
            const char* kCloverOrder[] = {"clover_1", "clover_2", "clover_3", "clover_4"};
            int startClover = 0;
            for (int i = 0; i < 4; ++i) {
                if (rule->cloverRequire == kCloverOrder[i]) {
                    startClover = i;
                    break;
                }
            }
            int availClovers = 0;
            for (int i = startClover; i < 4; ++i) {
                availClovers += GetMaterialCount(save, kCloverOrder[i]);
            }
            if (availClovers < rule->cloverAmount) return false;
        }
    }
    return true;
}

bool ProgressionSystem::UpgradeCardStar(
    SaveData& save,
    const std::string& cardId,
    const DataCatalog& catalog,
    bool requireMaterials
) const {
    if (!CanUpgradeCardStar(save, cardId, catalog, requireMaterials)) return false;

    OwnedCardSave* owned = FindOwnedCardMutable(save, cardId);
    if (!owned) return false;
    const int curMaxStar = GetCardMaxStar(save, cardId);
    const CardCraftRule* rule = GetCardUpgradeRule(curMaxStar + 1);
    if (!rule) return false;

    // Deduct spices (supporting higher-tier substitution like upstream obj_craft_confirm_btn)
    {
        const char* kSpiceOrder[] = {"natural_spices", "secret_spices", "royal_spices"};
        int startSpice = 0;
        for (int i = 0; i < 3; ++i) {
            if (rule->spicesRequire == kSpiceOrder[i]) {
                startSpice = i;
                break;
            }
        }
        int remaining = rule->spicesAmount;
        for (int i = startSpice; i < 3 && remaining > 0; ++i) {
            const int have = GetMaterialCount(save, kSpiceOrder[i]);
            const int take = std::min(have, remaining);
            if (take > 0) {
                AddMaterial(save, kSpiceOrder[i], -take);
                remaining -= take;
            }
        }
    }

    // Deduct clovers if required and available
    if (rule->cloverRequire != "none" && rule->cloverAmount > 0) {
        const char* kCloverOrder[] = {"clover_1", "clover_2", "clover_3", "clover_4"};
        int startClover = 0;
        for (int i = 0; i < 4; ++i) {
            if (rule->cloverRequire == kCloverOrder[i]) {
                startClover = i;
                break;
            }
        }
        int remaining = rule->cloverAmount;
        for (int i = startClover; i < 4 && remaining > 0; ++i) {
            const int have = GetMaterialCount(save, kCloverOrder[i]);
            const int take = std::min(have, remaining);
            if (take > 0) {
                AddMaterial(save, kCloverOrder[i], -take);
                remaining -= take;
            }
        }
    }

    save.gold -= rule->goldAmount;
    const int nextStar = std::min(kMaxCardStarLevel, curMaxStar + 1);
    owned->star = nextStar;
    save.materials["unlocked_star:" + cardId] = nextStar;
    save.pcMeta["pc_card_max_level:" + cardId] = std::to_string(nextStar);
    return true;
}

float ProgressionSystem::Get4399CloverMultiplier(int cloverTier) {
    static const float kMultipliers[5] = {1.0f, 1.2f, 1.4f, 1.8f, 2.0f};
    return kMultipliers[static_cast<size_t>(std::clamp(cloverTier, 0, 4))];
}

float ProgressionSystem::Compute4399CraftSuccessRate(int currentStar, int cloverTier) const {
    const int cur = std::clamp(currentStar, 0, kMaxCardStarLevel);
    if (cur >= kMaxCardStarLevel) return 0.0f;
    const float base = Base4399CraftRateForTargetStar(cur + 1);
    const float rate = base * Get4399CloverMultiplier(cloverTier);
    return std::clamp(rate, 0.0f, 100.0f);
}

int ProgressionSystem::Get4399CraftInsuranceFee(int targetStar) const {
    if (targetStar < 6) return 0;
    const CardCraftRule* rule = GetCardUpgradeRule(targetStar);
    if (!rule) return 0;
    return std::max(100, rule->goldAmount / 10);
}

bool ProgressionSystem::Attempt4399CardStarCraft(
    SaveData& save,
    const std::string& cardId,
    const DataCatalog& catalog,
    int cloverTier,
    bool useInsurance,
    int rngSeedOrRoll,
    CardCraft4399Result* outResult
) const {
    if (outResult) *outResult = CardCraft4399Result{};
    if (cardId == "magic_chicken") return false;
    if (!catalog.GetCards().empty() && catalog.FindCard(cardId) == nullptr) return false;
    OwnedCardSave* owned = FindOwnedCardMutable(save, cardId);
    if (!owned || owned->star >= kMaxCardStarLevel) return false;

    const int targetStar = owned->star + 1;
    const CardCraftRule* rule = GetCardUpgradeRule(targetStar);
    if (!rule) return false;

    const int tier = std::clamp(cloverTier, 0, 4);
    if (tier > 0 && GetMaterialCount(save, "clover_" + std::to_string(tier)) < 1) {
        return false;
    }

    const char* kSpiceOrder[] = {"natural_spices", "secret_spices", "royal_spices"};
    int startSpice = 0;
    for (int i = 0; i < 3; ++i) {
        if (rule->spicesRequire == kSpiceOrder[i]) {
            startSpice = i;
            break;
        }
    }
    int availSpices = 0;
    for (int i = startSpice; i < 3; ++i) {
        availSpices += GetMaterialCount(save, kSpiceOrder[i]);
    }
    if (availSpices < rule->spicesAmount) return false;

    const char* kCloverOrder[] = {"clover_1", "clover_2", "clover_3", "clover_4"};
    const bool ruleNeedsClover = (rule->cloverRequire != "none" && rule->cloverAmount > 0);
    int startClover = 0;
    if (ruleNeedsClover) {
        for (int i = 0; i < 4; ++i) {
            if (rule->cloverRequire == kCloverOrder[i]) {
                startClover = i;
                break;
            }
        }
        int availClovers = 0;
        for (int i = startClover; i < 4; ++i) {
            availClovers += GetMaterialCount(save, kCloverOrder[i]);
        }
        const int boosterInRange = (tier > 0 && (tier - 1) >= startClover) ? 1 : 0;
        if (availClovers < rule->cloverAmount + boosterInRange) return false;
    }

    const bool insuranceActive = useInsurance && targetStar >= 6;
    const int insuranceFee = insuranceActive ? Get4399CraftInsuranceFee(targetStar) : 0;
    const int totalGold = rule->goldAmount + insuranceFee;
    if (save.gold < totalGold) return false;

    {
        int remaining = rule->spicesAmount;
        for (int i = startSpice; i < 3 && remaining > 0; ++i) {
            const int have = GetMaterialCount(save, kSpiceOrder[i]);
            const int take = std::min(have, remaining);
            if (take > 0) {
                AddMaterial(save, kSpiceOrder[i], -take);
                remaining -= take;
            }
        }
    }
    if (tier > 0) {
        AddMaterial(save, "clover_" + std::to_string(tier), -1);
    }
    if (ruleNeedsClover) {
        int remaining = rule->cloverAmount;
        for (int i = startClover; i < 4 && remaining > 0; ++i) {
            const int have = GetMaterialCount(save, kCloverOrder[i]);
            const int take = std::min(have, remaining);
            if (take > 0) {
                AddMaterial(save, kCloverOrder[i], -take);
                remaining -= take;
            }
        }
    }
    save.gold -= totalGold;

    int roll = 0;
    if (rngSeedOrRoll >= 0) {
        roll = rngSeedOrRoll % 100;
    } else {
        uint32_t hash = 2166136261u;
        auto mix = [&hash](uint32_t v) {
            hash ^= v;
            hash *= 16777619u;
        };
        for (unsigned char c : cardId) mix(static_cast<uint32_t>(c));
        mix(static_cast<uint32_t>(owned->star));
        mix(static_cast<uint32_t>(save.gold));
        mix(static_cast<uint32_t>(GetMaterialCount(save, "natural_spices")));
        mix(static_cast<uint32_t>(GetMaterialCount(save, "secret_spices")));
        mix(static_cast<uint32_t>(GetMaterialCount(save, "royal_spices")));
        mix(static_cast<uint32_t>(tier));
        roll = static_cast<int>(hash % 100u);
    }

    const float rate = Compute4399CraftSuccessRate(owned->star, tier);
    const bool success = static_cast<float>(roll) < rate - 0.0001f;

    CardCraft4399Result res{};
    res.attempted = true;
    res.success = success;
    res.previousStar = owned->star;
    res.successRate = rate;
    res.goldSpent = totalGold;
    res.insuranceFee = insuranceFee;

    const int prevMaxStar = GetCardMaxStar(save, cardId);
    if (success) {
        owned->star = std::min(kMaxCardStarLevel, owned->star + 1);
        const int nextMax = std::max(prevMaxStar, owned->star);
        save.materials["unlocked_star:" + cardId] = nextMax;
        save.pcMeta["pc_card_max_level:" + cardId] = std::to_string(nextMax);
    } else if (targetStar >= 6) {
        if (insuranceActive) {
            res.starProtected = true;
        } else if (owned->star > 0) {
            owned->star -= 1;
            res.starDropped = true;
            if (res.previousStar >= prevMaxStar) {
                save.materials["unlocked_star:" + cardId] = owned->star;
                save.pcMeta["pc_card_max_level:" + cardId] = std::to_string(owned->star);
            }
        }
    }
    res.newStar = owned->star;
    if (outResult) *outResult = res;
    return success;
}

bool ProgressionSystem::EvolveCardShape(
    SaveData& save,
    const std::string& cardId,
    int targetShape,
    const DataCatalog& catalog
) const {
    if (targetShape < 0 || targetShape > kMaxCardShapeIndex) return false;
    OwnedCardSave* owned = FindOwnedCardMutable(save, cardId);
    if (!owned) return false;

    int maxAllowedShape = kMaxCardShapeIndex;
    if (!catalog.GetCards().empty()) {
        const CardDef* cd = catalog.FindCard(cardId);
        if (!cd) return false;
        maxAllowedShape = cd->shapes.empty() ? 0 : static_cast<int>(cd->shapes.size()) - 1;
    } else {
        auto it = cardMaxShapeByCatalog_.find(cardId);
        if (it != cardMaxShapeByCatalog_.end()) {
            maxAllowedShape = it->second;
        }
    }

    if (targetShape > maxAllowedShape) return false;

    if (targetShape > owned->maxShape) {
        owned->maxShape = targetShape;
        save.materials["unlocked_shape:" + cardId] = std::max(
            GetMapInt(save.materials, "unlocked_shape:" + cardId, 0), targetShape);
    }
    owned->shape = targetShape;
    return true;
}

bool ProgressionSystem::SetCardSkillLevel(
    SaveData& save,
    const std::string& cardId,
    int skillLevel,
    const DataCatalog& catalog
) const {
    if (cardId.empty()) return false;
    if (!catalog.GetCards().empty() && catalog.FindCard(cardId) == nullptr) return false;
    OwnedCardSave* owned = FindOwnedCardMutable(save, cardId);
    if (!owned) return false;
    int cap = std::clamp(save.maxSkillLevel, 0, 8);
    if (GetSettingFlag(save, "showcase_sandbox")) {
        cap = 8;
    }
    const int clamped = std::clamp(skillLevel, 0, cap);
    owned->skill = clamped;
    save.materials["pc_card_skill:" + cardId] = clamped;
    return true;
}

// ============================================================================
// 4. Materials, Gem Synthesis (3-to-1) & Gem Upgrade (0..15)
// ============================================================================

int ProgressionSystem::GetMaterialCount(const SaveData& save, const std::string& materialId) const {
    return std::max(0, GetMapInt(save.materials, materialId, 0));
}

void ProgressionSystem::AddMaterial(SaveData& save, const std::string& materialId, int delta) const {
    if (materialId.empty() || delta == 0) return;
    const int next = std::max(0, GetMaterialCount(save, materialId) + delta);
    save.materials[materialId] = next;
    if (materialId == "less_camp_coin" || materialId == "camp_coin") {
        save.campCurrency = std::max(0, save.campCurrency + delta);
    }
}

bool ProgressionSystem::SynthesizeMaterial(SaveData& save, const std::string& materialId) const {
    const MaterialDef* mat = FindMaterial(materialId);
    if (!mat || mat->nextTierId.empty()) return false;
    if (GetMaterialCount(save, materialId) < 3) return false;

    AddMaterial(save, materialId, -3);
    AddMaterial(save, mat->nextTierId, 1);
    return true;
}

bool ProgressionSystem::UnlockGem(SaveData& save, const std::string& gemId, int initialLevel) const {
    const GemDef* g = FindGem(gemId);
    if (!g) return false;
    const bool wasUnlocked = IsGemUnlocked(save, gemId);
    save.settings["gem:" + gemId] = true;
    const int clampedLv = std::clamp(initialLevel, 0, g->maxLevel);
    const int curLv = GetMapInt(save.materials, "gem_lv:" + gemId, 0);
    const int curMaxLv = GetMapInt(save.materials, "gem_max_lv:" + gemId, curLv);
    const int nextMaxLv = std::clamp(std::max({curMaxLv, curLv, clampedLv}), 0, g->maxLevel);
    save.materials["gem_max_lv:" + gemId] = nextMaxLv;
    if (!wasUnlocked || clampedLv > curLv) {
        save.materials["gem_lv:" + gemId] = std::max(curLv, clampedLv);
        return true;
    }
    return false;
}

bool ProgressionSystem::IsGemUnlocked(const SaveData& save, const std::string& gemId) const {
    if (GetSettingFlag(save, "gem:" + gemId)) return true;
    if (GetMapInt(save.materials, "gem_lv:" + gemId, -1) >= 0) return true;
    if (GetMaterialCount(save, gemId) > 0) return true;
    return false;
}

int ProgressionSystem::GetGemLevel(const SaveData& save, const std::string& gemId) const {
    const GemDef* g = FindGem(gemId);
    const int maxLv = g ? g->maxLevel : 15;
    return std::clamp(GetMapInt(save.materials, "gem_lv:" + gemId, 0), 0, maxLv);
}

int ProgressionSystem::GetGemMaxLevel(const SaveData& save, const std::string& gemId) const {
    if (!IsGemUnlocked(save, gemId)) return 0;
    const GemDef* g = FindGem(gemId);
    const int maxLv = g ? g->maxLevel : 15;
    const int curLv = GetGemLevel(save, gemId);
    const int storedMax = GetMapInt(save.materials, "gem_max_lv:" + gemId, curLv);
    return std::clamp(std::max(curLv, storedMax), 0, maxLv);
}

bool ProgressionSystem::SetGemLevel(SaveData& save, const std::string& gemId, int targetLevel) const {
    const GemDef* g = FindGem(gemId);
    if (!g || !IsGemUnlocked(save, gemId) || targetLevel < 0) return false;
    const int maxUnlockedLv = GetSettingFlag(save, "showcase_sandbox")
        ? g->maxLevel
        : GetGemMaxLevel(save, gemId);
    if (targetLevel > maxUnlockedLv) return false;
    save.materials["gem_max_lv:" + gemId] = maxUnlockedLv;
    save.materials["gem_lv:" + gemId] = targetLevel;
    return true;
}

void ProgressionSystem::AddGemStock(SaveData& save, const std::string& gemId, int level, int count) const {
    if (gemId.empty() || count == 0 || level < 0) return;
    const GemDef* g = FindGem(gemId);
    const int clampedLv = std::clamp(level, 0, g ? g->maxLevel : 15);
    const std::string key = "gem_stock:" + gemId + ":" + std::to_string(clampedLv);
    save.materials[key] = std::max(0, GetMapInt(save.materials, key, 0) + count);
    if (count > 0 && g != nullptr) {
        UnlockGem(save, gemId, clampedLv);
    }
}

int ProgressionSystem::GetGemStock(const SaveData& save, const std::string& gemId, int level) const {
    const std::string key = "gem_stock:" + gemId + ":" + std::to_string(std::max(0, level));
    return std::max(0, GetMapInt(save.materials, key, 0));
}

bool ProgressionSystem::CraftGem(SaveData& save, const std::string& gemOrMaterialId) const {
    // Case 1: 3-to-1 material synthesis (e.g. 3 less_crystal -> 1 middle_crystal)
    if (FindMaterial(gemOrMaterialId) != nullptr) {
        return SynthesizeMaterial(save, gemOrMaterialId);
    }

    const GemDef* gem = FindGem(gemOrMaterialId);
    if (!gem) return false;

    const int curLv = GetGemMaxLevel(save, gemOrMaterialId);
    if (IsGemUnlocked(save, gemOrMaterialId) && curLv >= gem->maxLevel) {
        return false;
    }

    // Case 2: Check explicit per-level gem stock (3 gems at level L -> 1 gem at level L+1)
    for (int lv = 0; lv < gem->maxLevel; ++lv) {
        if (GetGemStock(save, gemOrMaterialId, lv) >= 3) {
            return CraftGem(save, gemOrMaterialId, lv);
        }
    }

    // Case 3: Check raw gem count in save.materials[gemId] >= 3
    if (GetMaterialCount(save, gemOrMaterialId) >= 3) {
        AddMaterial(save, gemOrMaterialId, -3);
        const int nextLv = IsGemUnlocked(save, gemOrMaterialId) ? std::min(gem->maxLevel, curLv + 1) : 1;
        save.settings["gem:" + gemOrMaterialId] = true;
        save.materials["gem_lv:" + gemOrMaterialId] = std::max(curLv, nextLv);
        save.materials["gem_max_lv:" + gemOrMaterialId] = std::max(curLv, nextLv);
        AddGemStock(save, gemOrMaterialId, nextLv, 1);
        return true;
    }

    // Case 4: Synthesize using 3 lower-level enhancement crystals
    const char* kCrystals[] = {"less_crystal", "middle_crystal", "advanced_crystal"};
    for (const char* cid : kCrystals) {
        if (GetMaterialCount(save, cid) >= 3) {
            AddMaterial(save, cid, -3);
            const int nextLv = IsGemUnlocked(save, gemOrMaterialId) ? std::min(gem->maxLevel, curLv + 1) : 1;
            save.settings["gem:" + gemOrMaterialId] = true;
            save.materials["gem_lv:" + gemOrMaterialId] = std::max(curLv, nextLv);
            save.materials["gem_max_lv:" + gemOrMaterialId] = std::max(curLv, nextLv);
            return true;
        }
    }

    return false;
}

bool ProgressionSystem::CraftGem(SaveData& save, const std::string& gemId, int sourceLevel) const {
    const GemDef* gem = FindGem(gemId);
    if (!gem) return false;
    if (sourceLevel < 0 || sourceLevel >= gem->maxLevel) return false;

    if (GetGemStock(save, gemId, sourceLevel) >= 3) {
        AddGemStock(save, gemId, sourceLevel, -3);
        AddGemStock(save, gemId, sourceLevel + 1, 1);
        save.settings["gem:" + gemId] = true;
        const int nextMax = std::max(GetGemMaxLevel(save, gemId), sourceLevel + 1);
        save.materials["gem_lv:" + gemId] = std::max(GetGemLevel(save, gemId), sourceLevel + 1);
        save.materials["gem_max_lv:" + gemId] = nextMax;
        return true;
    }

    if (GetMaterialCount(save, gemId) >= 3) {
        AddMaterial(save, gemId, -3);
        AddGemStock(save, gemId, sourceLevel + 1, 1);
        save.settings["gem:" + gemId] = true;
        const int nextMax = std::max(GetGemMaxLevel(save, gemId), sourceLevel + 1);
        save.materials["gem_lv:" + gemId] = std::max(GetGemLevel(save, gemId), sourceLevel + 1);
        save.materials["gem_max_lv:" + gemId] = nextMax;
        return true;
    }
    return false;
}

bool ProgressionSystem::CanUpgradeGem(const SaveData& save, const std::string& gemId, bool requireCrystals) const {
    const GemDef* gem = FindGem(gemId);
    if (!gem || !IsGemUnlocked(save, gemId)) return false;

    const int curLv = GetGemMaxLevel(save, gemId);
    const int maxLvAllowed = std::min(gem->maxLevel, GetMaxGemLevelAllowed(save));
    if (curLv >= maxLvAllowed) return false;

    const GemCraftRule* rule = GetGemUpgradeRule(curLv + 1);
    if (!rule || save.gold < rule->goldAmount) return false;

    if (requireCrystals) {
        const char* kCrystalOrder[] = {"less_crystal", "middle_crystal", "advanced_crystal"};
        int startIdx = 0;
        for (int i = 0; i < 3; ++i) {
            if (rule->crystalRequire == kCrystalOrder[i]) {
                startIdx = i;
                break;
            }
        }
        int avail = 0;
        for (int i = startIdx; i < 3; ++i) {
            avail += GetMaterialCount(save, kCrystalOrder[i]);
        }
        if (avail < rule->crystalAmount) return false;
    }
    return true;
}

bool ProgressionSystem::UpgradeGem(SaveData& save, const std::string& gemId, bool requireCrystals) const {
    if (!CanUpgradeGem(save, gemId, requireCrystals)) return false;
    const int curLv = GetGemMaxLevel(save, gemId);
    const GemCraftRule* rule = GetGemUpgradeRule(curLv + 1);
    if (!rule) return false;

    const char* kCrystalOrder[] = {"less_crystal", "middle_crystal", "advanced_crystal"};
    int startIdx = 0;
    for (int i = 0; i < 3; ++i) {
        if (rule->crystalRequire == kCrystalOrder[i]) {
            startIdx = i;
            break;
        }
    }

    int remaining = rule->crystalAmount;
    for (int i = startIdx; i < 3 && remaining > 0; ++i) {
        const int have = GetMaterialCount(save, kCrystalOrder[i]);
        const int take = std::min(have, remaining);
        if (take > 0) {
            AddMaterial(save, kCrystalOrder[i], -take);
            remaining -= take;
        }
    }

    save.gold -= rule->goldAmount;
    save.settings["gem:" + gemId] = true;
    save.materials["gem_lv:" + gemId] = curLv + 1;
    save.materials["gem_max_lv:" + gemId] = curLv + 1;
    return true;
}

bool ProgressionSystem::EquipCardGem(SaveData& save, const std::string& cardId, int gemNumericId) const {
    OwnedCardSave* owned = FindOwnedCardMutable(save, cardId);
    if (!owned) return false;
    if (gemNumericId == 0) {
        owned->gemId = 0;
        return true;
    }
    const GemDef* gem = FindGemByNumericId(gemNumericId);
    if (!gem || !IsGemUnlocked(save, gem->id)) return false;
    owned->gemId = gem->numericId;
    return true;
}

bool ProgressionSystem::EquipCardGem(SaveData& save, const std::string& cardId, const std::string& gemId) const {
    if (gemId.empty() || gemId == "none") {
        return EquipCardGem(save, cardId, 0);
    }
    const GemDef* gem = FindGem(gemId);
    if (!gem) return false;
    return EquipCardGem(save, cardId, gem->numericId);
}

bool ProgressionSystem::EquipCardAttire(SaveData& save, const std::string& cardId, int attireNumericId) const {
    OwnedCardSave* owned = FindOwnedCardMutable(save, cardId);
    if (!owned) return false;
    if (attireNumericId == 0) {
        owned->attireId = 0;
        return true;
    }
    const AttireDef* attire = FindAttireByNumericId(attireNumericId);
    if (!attire || attire->IsPlayerAttire()) return false;
    if (attire->targetCard != cardId) return false;
    if (!IsAttireUnlocked(save, attire->id)) return false;
    owned->attireId = attire->numericId;
    return true;
}

bool ProgressionSystem::EquipCardAttire(SaveData& save, const std::string& cardId, const std::string& attireId) const {
    if (attireId.empty() || attireId == "none") {
        return EquipCardAttire(save, cardId, 0);
    }
    const AttireDef* attire = FindAttire(attireId);
    if (!attire) return false;
    return EquipCardAttire(save, cardId, attire->numericId);
}

std::string ProgressionSystem::GetCardEquippedAttireSprite(
    const SaveData& save,
    const std::string& cardId,
    int shape
) const {
    const OwnedCardSave* owned = FindOwnedCard(save, cardId);
    if (!owned || owned->attireId <= 0) return "";
    const AttireDef* attire = FindAttireByNumericId(owned->attireId);
    if (!attire || attire->targetCard != cardId || attire->sprites.empty()) return "";
    const int idx = std::clamp(shape, 0, static_cast<int>(attire->sprites.size()) - 1);
    return attire->sprites[static_cast<size_t>(idx)];
}

std::string ProgressionSystem::GetCardEquippedSlotIconSprite(
    const SaveData& save,
    const std::string& cardId,
    int shape
) const {
    const OwnedCardSave* owned = FindOwnedCard(save, cardId);
    if (!owned || owned->attireId <= 0) return "";
    const AttireDef* attire = FindAttireByNumericId(owned->attireId);
    if (!attire || attire->targetCard != cardId || attire->cardSlotIcons.empty()) return "";
    const int idx = std::clamp(shape, 0, static_cast<int>(attire->cardSlotIcons.size()) - 1);
    return attire->cardSlotIcons[static_cast<size_t>(idx)];
}

// ============================================================================
// 5. Player Weapons & Player Attires
// ============================================================================

bool ProgressionSystem::UnlockWeapon(SaveData& save, const std::string& weaponId) const {
    if (!weapons_.empty() && FindWeapon(weaponId) == nullptr) return false;
    const bool already = IsWeaponUnlocked(save, weaponId);
    save.settings["weapon:" + weaponId] = true;
    return !already;
}

bool ProgressionSystem::IsWeaponUnlocked(const SaveData& save, const std::string& weaponId) const {
    if (weaponId == "long_bao_gun" && save.equippedWeapon == "long_bao_gun") return true;
    return GetSettingFlag(save, "weapon:" + weaponId) || GetMaterialCount(save, "weapon:" + weaponId) > 0;
}

bool ProgressionSystem::EquipWeapon(SaveData& save, const std::string& weaponId) const {
    if (weaponId.empty() || weaponId == "none" || weaponId == "none:main_weapon") {
        save.equippedWeapon.clear();
        save.materials["equip_slot:main_weapon"] = 0;
        return true;
    }
    if (weaponId == "none:secondary_weapon") {
        save.materials["equip_slot:secondary_weapon"] = 0;
        return true;
    }
    if (weaponId == "none:super_weapon") {
        save.materials["equip_slot:super_weapon"] = 0;
        return true;
    }
    const WeaponDef* w = FindWeapon(weaponId);
    if (!w || !IsWeaponUnlocked(save, weaponId)) return false;

    if (w->slot == "main_weapon") {
        save.equippedWeapon = weaponId;
    }
    save.materials["equip_slot:" + w->slot] = w->numericId;
    return true;
}

std::string ProgressionSystem::GetEquippedWeaponInSlot(const SaveData& save, const std::string& slot) const {
    const std::string slotKey = "equip_slot:" + slot;
    auto slotIt = save.materials.find(slotKey);
    if (slotIt != save.materials.end()) {
        if (slotIt->second <= 0) return "";
        if (const WeaponDef* w = FindWeaponByNumericId(slotIt->second)) {
            if (w->slot == slot) return w->id;
        }
        return "";
    }
    if (!save.equippedWeapon.empty()) {
        if (const WeaponDef* eq = FindWeapon(save.equippedWeapon)) {
            if (eq->slot == slot) return eq->id;
        }
    }
    return "";
}

bool ProgressionSystem::EquipWeaponGem(SaveData& save, const std::string& slot, const std::string& gemId) const {
    if (slot != "main_weapon" && slot != "secondary_weapon" && slot != "super_weapon") {
        return false;
    }
    if (gemId.empty() || gemId == "none") {
        save.materials["equip_gem:" + slot] = 0;
        save.materials["equip_gem_n:" + slot + ":0"] = 0;
        return true;
    }
    const GemDef* g = FindGem(gemId);
    if (!g || g->slot != slot || !IsGemUnlocked(save, gemId)) return false;
    const std::string key0 = "equip_gem_n:" + slot + ":0";
    for (int j = 1; j < 3; ++j) {
        const std::string keyJ = "equip_gem_n:" + slot + ":" + std::to_string(j);
        if (GetMapInt(save.materials, keyJ, 0) == g->numericId) {
            save.materials[keyJ] = 0;
        }
    }
    save.materials[key0] = g->numericId;
    save.materials["equip_gem:" + slot] = g->numericId;
    return true;
}

std::string ProgressionSystem::GetEquippedWeaponGem(const SaveData& save, const std::string& slot) const {
    const int numId = GetMapInt(save.materials, "equip_gem:" + slot, 0);
    if (const GemDef* g = FindGemByNumericId(numId)) {
        return g->id;
    }
    return "";
}

bool ProgressionSystem::EquipWeaponGemAtSlot(
    SaveData& save,
    const std::string& slot,
    int idx,
    const std::string& gemId
) const {
    if (slot != "main_weapon" && slot != "secondary_weapon" && slot != "super_weapon") {
        return false;
    }
    if (idx < 0 || idx > 2) return false;
    const auto slotKey = [&](int i) {
        return "equip_gem_n:" + slot + ":" + std::to_string(i);
    };
    const bool clearSlot = gemId.empty() || gemId == "none";
    int numericId = 0;
    if (!clearSlot) {
        const GemDef* g = FindGem(gemId);
        if (!g || g->slot != slot || !IsGemUnlocked(save, gemId)) return false;
        numericId = g->numericId;
        for (int j = 0; j < 3; ++j) {
            if (j == idx) continue;
            if (GetMapInt(save.materials, slotKey(j), 0) == numericId) {
                save.materials[slotKey(j)] = 0;
            }
        }
    }
    save.materials[slotKey(idx)] = numericId;

    // Mirror slot 0 or the first non-empty gem into the legacy single-gem key.
    int legacySync = 0;
    for (int j = 0; j < 3; ++j) {
        const int v = GetMapInt(save.materials, slotKey(j), 0);
        if (v > 0) {
            legacySync = v;
            break;
        }
    }
    save.materials["equip_gem:" + slot] = legacySync;
    return true;
}

std::string ProgressionSystem::GetEquippedWeaponGemAtSlot(
    const SaveData& save,
    const std::string& slot,
    int idx
) const {
    if (slot != "main_weapon" && slot != "secondary_weapon" && slot != "super_weapon") {
        return "";
    }
    if (idx < 0 || idx > 2) return "";
    const std::string key = "equip_gem_n:" + slot + ":" + std::to_string(idx);
    int numId = GetMapInt(save.materials, key, 0);
    if (idx == 0 && save.materials.find(key) == save.materials.end()) {
        // Legacy saves only stored the first gem in equip_gem:<slot>.
        numId = GetMapInt(save.materials, "equip_gem:" + slot, 0);
    }
    if (const GemDef* g = FindGemByNumericId(numId)) {
        return g->id;
    }
    return "";
}

bool ProgressionSystem::UnlockAttire(SaveData& save, const std::string& attireId) const {
    if (!attires_.empty() && FindAttire(attireId) == nullptr) return false;
    const bool already = IsAttireUnlocked(save, attireId);
    save.settings["attire:" + attireId] = true;
    return !already;
}

bool ProgressionSystem::IsAttireUnlocked(const SaveData& save, const std::string& attireId) const {
    return GetSettingFlag(save, "attire:" + attireId) || GetMaterialCount(save, "attire:" + attireId) > 0;
}

bool ProgressionSystem::EquipPlayerAttire(SaveData& save, const std::string& attireId) const {
    if (attireId.empty() || attireId == "none") {
        save.materials["equip_player_attire"] = 0;
        return true;
    }
    const AttireDef* a = FindAttire(attireId);
    if (!a || !a->IsPlayerAttire() || !IsAttireUnlocked(save, attireId)) return false;
    save.materials["equip_player_attire"] = a->numericId;
    return true;
}

std::string ProgressionSystem::GetEquippedPlayerAttire(const SaveData& save) const {
    const int numId = GetMapInt(save.materials, "equip_player_attire", 0);
    if (const AttireDef* a = FindAttireByNumericId(numId); a && a->IsPlayerAttire()) {
        return a->id;
    }
    return "";
}

// ============================================================================
// 6. Cookbooks (30 recipes across 3 tiers, up to 2 fragment-unlocked slots per tier)
// ============================================================================

int ProgressionSystem::GetUnlockedCookbookSlots(const SaveData& save, int rank) const {
    if (rank < 0 || rank > 2) return 0;
    if (GetSettingFlag(save, "showcase_sandbox")) {
        return kMaxCookbooksPerTier;
    }
    static const char* const kFragIds[3] = {
        "copper_cookbook_fragment",
        "silver_cookbook_fragment",
        "gold_cookbook_fragment",
    };
    return std::clamp(GetMaterialCount(save, kFragIds[rank]), 0, kMaxCookbooksPerTier);
}

bool ProgressionSystem::IsCookbookEquipped(const SaveData& save, const std::string& cookbookId) const {
    const CookbookDef* def = FindCookbook(cookbookId);
    if (!def) return false;
    const auto& tierList = save.equippedCookbook[static_cast<size_t>(def->rank)];
    return std::find(tierList.begin(), tierList.end(), cookbookId) != tierList.end();
}

bool ProgressionSystem::EquipCookbook(SaveData& save, const std::string& cookbookId) const {
    const CookbookDef* def = FindCookbook(cookbookId);
    if (!def) return false;
    auto& tierList = save.equippedCookbook[static_cast<size_t>(def->rank)];
    if (std::find(tierList.begin(), tierList.end(), cookbookId) != tierList.end()) {
        return true;
    }
    if (static_cast<int>(tierList.size()) >= kMaxCookbooksPerTier) {
        return false;
    }
    tierList.push_back(cookbookId);
    return true;
}

bool ProgressionSystem::UnequipCookbook(SaveData& save, const std::string& cookbookId) const {
    const CookbookDef* def = FindCookbook(cookbookId);
    if (!def) return false;
    auto& tierList = save.equippedCookbook[static_cast<size_t>(def->rank)];
    auto it = std::find(tierList.begin(), tierList.end(), cookbookId);
    if (it == tierList.end()) return false;
    tierList.erase(it);
    return true;
}

bool ProgressionSystem::ToggleCookbook(SaveData& save, const std::string& cookbookId) const {
    if (IsCookbookEquipped(save, cookbookId)) {
        return UnequipCookbook(save, cookbookId);
    }
    const CookbookDef* def = FindCookbook(cookbookId);
    if (!def) return false;
    const int unlockedSlots = GetUnlockedCookbookSlots(save, def->rank);
    const auto& tierList = save.equippedCookbook[static_cast<size_t>(def->rank)];
    if (static_cast<int>(tierList.size()) >= unlockedSlots) {
        return false;
    }
    return EquipCookbook(save, cookbookId);
}

CookbookBonuses ProgressionSystem::ComputeCookbookBonuses(const SaveData& save) const {
    CookbookBonuses bonuses{};
    std::vector<std::string> seen;

    for (size_t tier = 0; tier < save.equippedCookbook.size(); ++tier) {
        const auto& list = save.equippedCookbook[tier];
        int tierUsed = 0;
        for (const auto& cid : list) {
            if (tierUsed >= kMaxCookbooksPerTier) break;
            if (std::find(seen.begin(), seen.end(), cid) != seen.end()) continue;
            const CookbookDef* def = FindCookbook(cid);
            if (!def) continue;

            seen.push_back(cid);
            ++tierUsed;
            ++bonuses.equippedCount;

            if (def->id == "grape_wine") {
                bonuses.grapeWineFastGrow = true;
                bonuses.flameMultiplier *= 1.10f;
            }
            if (def->id == "pineapple_pudding") {
                bonuses.pineapplePuddingReflect = true;
            }
            if (def->id == "sun_cake") {
                bonuses.flameMultiplier *= 1.08f;
            }

            for (const auto& mod : def->modifs) {
                for (const auto& targetCard : mod.cardIds) {
                    CardStatBonus& cb = bonuses.perCard[targetCard];
                    if (mod.modifType == "hp") {
                        if (mod.modifCalc == "multiply") cb.hpMul *= mod.amount;
                        else cb.hpAdd += mod.amount;
                    } else if (mod.modifType == "atk") {
                        if (mod.modifCalc == "multiply") cb.atkMul *= mod.amount;
                        else cb.atkAdd += mod.amount;
                    } else if (mod.modifType == "cooldown") {
                        if (mod.modifCalc == "multiply") cb.cooldownMul *= mod.amount;
                        else cb.cooldownAddFrames += static_cast<int>(std::lround(mod.amount));
                    } else if (mod.modifType == "cycle") {
                        if (mod.modifCalc == "multiply") cb.cycleMul *= mod.amount;
                        else cb.cycleAddFrames += static_cast<int>(std::lround(mod.amount));
                    } else if (mod.modifType == "cost") {
                        if (mod.modifCalc == "multiply") cb.costMul *= mod.amount;
                        else cb.costAdd += static_cast<int>(std::lround(mod.amount));
                    }
                }

                if (mod.modifType == "hp" && mod.modifCalc == "multiply" && mod.amount > 1.0f) {
                    bonuses.hpMultiplier = std::max(bonuses.hpMultiplier, mod.amount);
                } else if (mod.modifType == "atk" && mod.modifCalc == "multiply" && mod.amount > 1.0f) {
                    bonuses.attackMultiplier *= mod.amount;
                } else if (mod.modifType == "cooldown" && mod.modifCalc == "plus") {
                    bonuses.flatCooldownDeltaFrames += static_cast<int>(std::lround(mod.amount));
                } else if (mod.modifType == "cycle" && mod.modifCalc == "plus") {
                    bonuses.flatCycleDeltaFrames += static_cast<int>(std::lround(mod.amount));
                    bonuses.attackMultiplier *= 1.04f;
                } else if (mod.modifType == "cost" && mod.modifCalc == "plus") {
                    bonuses.flatCostDelta += static_cast<int>(std::lround(mod.amount));
                }
            }
        }
    }

    if (bonuses.flatCooldownDeltaFrames < 0) {
        bonuses.cooldownMultiplier = std::clamp(
            1.0f + static_cast<float>(bonuses.flatCooldownDeltaFrames) / 3600.0f,
            0.50f,
            0.98f
        );
    }

    if (bonuses.equippedCount > 0) {
        const float aura = 1.0f + 0.02f * static_cast<float>(bonuses.equippedCount);
        bonuses.flameMultiplier = std::max(bonuses.flameMultiplier, aura);
        bonuses.attackMultiplier = std::max(bonuses.attackMultiplier, aura);
        bonuses.hpMultiplier = std::max(bonuses.hpMultiplier, aura);
        if (bonuses.cooldownMultiplier >= 1.0f) {
            bonuses.cooldownMultiplier = std::max(0.82f, 1.0f - 0.02f * static_cast<float>(bonuses.equippedCount));
        }
    }

    return bonuses;
}

void ProgressionSystem::ApplyBonusesToBattleWorld(
    BattleWorld& world,
    const DataCatalog& catalog,
    const SaveData& save
) const {
    // Upstream applies only equipped cookbook modifiers (and grape_wine on goblet_lamp)
    // to CardDefs; 3x3 guard_gem/strength_gem field auras are applied around the deployed
    // protagonist by BattlePlayerSystem::ApplyFieldBuffs.
    const CookbookBonuses cb = ComputeCookbookBonuses(save);
    for (const auto& baseDef : catalog.GetCards()) {
        CardDef modified = cb.ApplyToCardDef(baseDef);
        world.RegisterCardDef(std::move(modified));
    }
}

// ============================================================================
// 7. Shop & Camp Shop (77 items)
// ============================================================================

int ProgressionSystem::GetMaxDeckSlots(const SaveData& save) const {
    const int stored = GetMapInt(save.materials, "max_deck_slots", kDefaultMaxDeckSlots);
    return std::clamp(stored, 5, kAbsoluteMaxDeckSlots);
}

void ProgressionSystem::SetMaxDeckSlots(SaveData& save, int maxSlots) const {
    save.materials["max_deck_slots"] = std::clamp(maxSlots, 5, kAbsoluteMaxDeckSlots);
}

bool ProgressionSystem::IsShopItemSoldOut(const SaveData& save, const std::string& goodId) const {
    const ShopGoodDef* good = FindShopGood(goodId);
    if (!good) return true;

    if (good->type == "card") {
        return FindOwnedCard(save, good->unlockItemId) != nullptr;
    }
    if (good->type == "weapon") {
        return IsWeaponUnlocked(save, good->unlockItemId);
    }
    if (good->type == "gem") {
        return IsGemUnlocked(save, good->unlockItemId);
    }
    if (good->type == "card_attire" || good->type == "player_attire") {
        return IsAttireUnlocked(save, good->unlockItemId);
    }
    if (good->type == "item") {
        ShovelLevel targetShovel = ShovelLevel::Normal;
        if (ShovelTargetFromUnlockItemId(good->unlockItemId, targetShovel)) {
            return static_cast<int>(GetShovelLevel(save)) >= static_cast<int>(targetShovel);
        }
        const int slots = GetMaxDeckSlots(save);
        if (good->unlockItemId == "card_slot") return slots >= 18;
        if (good->unlockItemId == "card_slot_19") return slots >= 19 || GetSettingFlag(save, "shop_slot:19");
        if (good->unlockItemId == "card_slot_20") return slots >= 20 || GetSettingFlag(save, "shop_slot:20");
        if (good->unlockItemId == "card_slot_21") return slots >= 21 || GetSettingFlag(save, "shop_slot:21");
        return false;
    }
    if (good->type == "camp") {
        if (const OwnedCardSave* oc = FindOwnedCard(save, good->unlockItemId)) {
            return oc->maxShape >= good->targetShape;
        }
        return false;
    }
    return false;
}

bool ProgressionSystem::CanBuyShopItem(const SaveData& save, const std::string& goodId) const {
    const ShopGoodDef* good = FindShopGood(goodId);
    if (!good || IsShopItemSoldOut(save, goodId)) return false;

    if (good->type == "item") {
        ShovelLevel targetShovel = ShovelLevel::Normal;
        if (ShovelTargetFromUnlockItemId(good->unlockItemId, targetShovel)) {
            if (static_cast<int>(GetShovelLevel(save)) + 1 != static_cast<int>(targetShovel)) {
                return false;
            }
        } else {
            const int slots = GetMaxDeckSlots(save);
            if (good->unlockItemId == "card_slot" && slots >= 18) return false;
            if (good->unlockItemId == "card_slot_19" && slots < 18) return false;
            if (good->unlockItemId == "card_slot_20" && slots < 19) return false;
            if (good->unlockItemId == "card_slot_21" && slots < 20) return false;
        }
    }

    if (good->IsCampShopItem()) {
        // v3.2.0 obj_camp_shop_buy_btn/Mouse_4.gml: base card must be unlocked, and
        // historical maxShape (NOT current down-tuned shape!) must equal targetShape - 1.
        const OwnedCardSave* oc = FindOwnedCard(save, good->unlockItemId);
        if (!oc) return false;
        if (good->targetShape > 0 && oc->maxShape != good->targetShape - 1) {
            return false;
        }
        const std::string coinKey = good->coinType.empty() ? "less_camp_coin" : good->coinType;
        const int matCoin = GetMaterialCount(save, coinKey);
        if (matCoin >= good->cost) return true;
        const bool hasExplicitCoinMaterials =
            save.materials.find("less_camp_coin") != save.materials.end() ||
            save.materials.find("camp_coin") != save.materials.end();
        return !hasExplicitCoinMaterials && save.campCurrency >= good->cost;
    }
    return save.gold >= good->cost;
}

bool ProgressionSystem::BuyShopItem(SaveData& save, const std::string& goodId) const {
    const ShopGoodDef* good = FindShopGood(goodId);
    if (!good || !CanBuyShopItem(save, goodId)) return false;

    // Deduct currency (camp coins / campCurrency or gold)
    if (good->IsCampShopItem()) {
        const std::string coinKey = good->coinType.empty() ? "less_camp_coin" : good->coinType;
        const int matCoin = GetMaterialCount(save, coinKey);
        if (matCoin >= good->cost) {
            save.materials[coinKey] = matCoin - good->cost;
            save.campCurrency = std::max(0, save.campCurrency - good->cost);
        } else {
            save.campCurrency = std::max(0, save.campCurrency - good->cost);
        }
    } else {
        save.gold -= good->cost;
    }

    // Grant unlock
    if (good->type == "card") {
        const int pendingShape = GetMapInt(save.materials, "unlocked_shape:" + good->unlockItemId, 0);
        const int initSkill = std::clamp(save.maxSkillLevel, 0, 8);
        OwnedCardSave oc{};
        oc.id = good->unlockItemId;
        oc.star = 0;
        oc.maxShape = pendingShape;
        oc.shape = pendingShape;
        oc.skill = initSkill;
        save.materials["unlocked_star:" + oc.id] = 0;
        save.pcMeta["pc_card_max_level:" + oc.id] = "0";
        save.materials["unlocked_shape:" + oc.id] = pendingShape;
        save.materials["pc_card_skill:" + oc.id] = initSkill;
        save.cards.push_back(std::move(oc));
        return true;
    }
    if (good->type == "weapon") {
        UnlockWeapon(save, good->unlockItemId);
        return true;
    }
    if (good->type == "gem") {
        UnlockGem(save, good->unlockItemId, 0);
        return true;
    }
    if (good->type == "card_attire" || good->type == "player_attire") {
        UnlockAttire(save, good->unlockItemId);
        return true;
    }
    if (good->type == "item") {
        ShovelLevel targetShovel = ShovelLevel::Normal;
        if (ShovelTargetFromUnlockItemId(good->unlockItemId, targetShovel)) {
            SetShovelLevel(save, targetShovel);
            return true;
        }
        const int slots = GetMaxDeckSlots(save);
        if (good->unlockItemId == "card_slot") {
            SetMaxDeckSlots(save, std::min(18, slots + 1));
        } else if (good->unlockItemId == "card_slot_19") {
            SetMaxDeckSlots(save, 19);
            save.settings["shop_slot:19"] = true;
        } else if (good->unlockItemId == "card_slot_20") {
            SetMaxDeckSlots(save, 20);
            save.settings["shop_slot:20"] = true;
        } else if (good->unlockItemId == "card_slot_21") {
            SetMaxDeckSlots(save, 21);
            save.settings["shop_slot:21"] = true;
        }
        return true;
    }
    if (good->type == "camp") {
        const int tShape = std::clamp(good->targetShape, 0, kMaxCardShapeIndex);
        save.materials["unlocked_shape:" + good->unlockItemId] = std::max(
            GetMapInt(save.materials, "unlocked_shape:" + good->unlockItemId, 0), tShape);
        if (OwnedCardSave* existing = FindOwnedCardMutable(save, good->unlockItemId)) {
            // Preserve current star & maxStar; only promote shape & maxShape (v3.2.0 fix).
            existing->maxShape = std::max(existing->maxShape, tShape);
            existing->shape = tShape;
        }
        return true;
    }
    return false;
}

// ============================================================================
// 8. Tasks (93 tasks)
// ============================================================================

bool ProgressionSystem::IsTaskClaimed(const SaveData& save, const std::string& taskId) const {
    return GetSettingFlag(save, "task_claimed:" + taskId);
}

bool ProgressionSystem::IsTaskViewed(const SaveData& save, const std::string& taskId) const {
    return GetSettingFlag(save, "task_viewed:" + taskId);
}

void ProgressionSystem::MarkTaskViewed(SaveData& save, const std::string& taskId) const {
    if (FindTask(taskId) == nullptr) return;
    save.settings["task_viewed:" + taskId] = true;
}

bool ProgressionSystem::IsTaskUnlocked(const SaveData& save, const std::string& taskId) const {
    if (FindTask(taskId) == nullptr) return false;
    if (GetSettingFlag(save, "task_unlocked:" + taskId) ||
        GetSettingFlag(save, "task_completed:" + taskId) ||
        IsTaskClaimed(save, taskId)) {
        return true;
    }
    if (taskId == "main_level_0" || taskId == "card_upgrade_1" ||
        taskId == "flame_save_1" || taskId == "perfect_challenge_1" ||
        taskId == "hardcore_challenge_1") {
        return true;
    }
    if ((taskId == "undersea_level_0" || taskId == "camp_level_0" || taskId == "desert_level_0") &&
        save.playerLevel >= 20) {
        return true;
    }
    if (taskId == "ruins_level_0" && save.playerLevel >= 36) {
        return true;
    }
    for (const auto& t : tasks_) {
        if (t.taskUnlock == taskId &&
            (IsTaskClaimed(save, t.id) || GetSettingFlag(save, "task_completed:" + t.id))) {
            return true;
        }
    }
    return false;
}

void ProgressionSystem::RecordBattleChallengeStats(
    SaveData& save,
    const std::string& levelId,
    int flameLeft,
    int catLoss,
    int cardLoss,
    int clearTimeSec,
    bool usedWeaponsOrGems
) const {
    if (levelId.empty()) return;
    const int safeFlame = std::max(0, flameLeft);
    const int safeCat = std::max(0, catLoss);
    const int safeCard = std::max(0, cardLoss);
    const int safeTime = std::max(1, clearTimeSec);

    save.materials["stats_recorded:" + levelId] = 1;
    save.materials["best_flame:" + levelId] = std::max(
        GetMapInt(save.materials, "best_flame:" + levelId, 0), safeFlame);

    const int prevCat = GetMapInt(save.materials, "min_cat_loss:" + levelId, -1);
    save.materials["min_cat_loss:" + levelId] = (prevCat < 0)
        ? safeCat
        : std::min(prevCat, safeCat);

    const int prevCard = GetMapInt(save.materials, "min_card_loss:" + levelId, -1);
    save.materials["min_card_loss:" + levelId] = (prevCard < 0)
        ? safeCard
        : std::min(prevCard, safeCard);

    const int prevTime = GetMapInt(save.materials, "min_clear_time:" + levelId, -1);
    save.materials["min_clear_time:" + levelId] = (prevTime < 0)
        ? safeTime
        : std::min(prevTime, safeTime);

    const bool noWeaponsEquippedNow = GetEquippedWeaponInSlot(save, "main_weapon").empty() &&
        GetEquippedWeaponInSlot(save, "secondary_weapon").empty() &&
        GetEquippedWeaponInSlot(save, "super_weapon").empty();
    if (!usedWeaponsOrGems || noWeaponsEquippedNow) {
        save.settings["no_weapon_clear:" + levelId] = true;
    }

    // Upstream obj_task_manager/Create_0.gml: evaluate unlocked single-battle tasks right at
    // victory settlement and immediately mark completed + unlock the next task in the chain!
    const int nextClearsOnLevel = GetMapInt(save.clearedLevels, levelId, 0) + 1;
    for (const auto& task : tasks_) {
        if (IsTaskClaimed(save, task.id) || GetSettingFlag(save, "task_completed:" + task.id)) {
            continue;
        }
        if (!IsTaskUnlocked(save, task.id)) continue;

        bool hasNonZeroReward = false;
        for (const auto& rw : task.rewards) {
            if (rw.amount > 0) {
                hasNonZeroReward = true;
                break;
            }
        }
        if (!hasNonZeroReward && !task.rewards.empty()) continue;

        bool targetsThisLevel = false;
        bool allMet = !task.requirements.empty();
        for (const auto& req : task.requirements) {
            if (req.type == "level_complete") {
                if (req.targetLevel == levelId) {
                    targetsThisLevel = true;
                    if (nextClearsOnLevel < req.require) allMet = false;
                } else {
                    if (GetMapInt(save.clearedLevels, req.targetLevel, 0) < req.require) allMet = false;
                }
            } else if (req.type == "flame_left") {
                if (safeFlame < req.require) allMet = false;
            } else if (req.type == "cat_loss") {
                if (safeCat > req.require) allMet = false;
            } else if (req.type == "card_loss") {
                if (safeCard > req.require) allMet = false;
            } else if (req.type == "time_limit") {
                if (req.require <= 0 || safeTime > req.require) allMet = false;
            } else if (req.type == "weapon_limit") {
                if (usedWeaponsOrGems && !noWeaponsEquippedNow) allMet = false;
            } else if (req.type == "slot_limit") {
                if (!save.activeDeck.empty() && static_cast<int>(save.activeDeck.size()) > req.require) {
                    allMet = false;
                }
            } else if (req.type == "card_type_limit") {
                for (const auto& cid : save.activeDeck) {
                    if (MatchesProhibitedCardType(cid, req.limitCardType)) {
                        allMet = false;
                        break;
                    }
                }
            } else if (req.type == "card_progress_limit") {
                for (const auto& cid : save.activeDeck) {
                    if (const OwnedCardSave* oc = FindOwnedCard(save, cid)) {
                        if (oc->star > req.cardLevelLimit || oc->shape > req.cardShapeLimit ||
                            oc->skill > req.cardSkillLimit) {
                            allMet = false;
                            break;
                        }
                    }
                }
            } else if (req.type == "card_upgrade") {
                int count = 0;
                for (const auto& oc : save.cards) {
                    if (GetCardMaxStar(save, oc.id) >= req.targetCardLevel) ++count;
                }
                if (count < req.require) allMet = false;
            }
            if (!allMet) break;
        }

        if (targetsThisLevel && allMet) {
            save.settings["task_unlocked:" + task.id] = true;
            save.settings["task_completed:" + task.id] = true;
            if (!task.taskUnlock.empty() && task.taskUnlock != "none") {
                save.settings["task_unlocked:" + task.taskUnlock] = true;
            }
        }
    }
}

std::vector<std::pair<int, int>> ProgressionSystem::GetTaskRequirementProgress(
    const SaveData& save,
    const std::string& taskId
) const {
    std::vector<std::pair<int, int>> result;
    const TaskDef* task = FindTask(taskId);
    if (!task) return result;

    std::string primaryTargetLevel;
    for (const auto& req : task->requirements) {
        if (req.type == "level_complete" && !req.targetLevel.empty()) {
            primaryTargetLevel = req.targetLevel;
            break;
        }
    }
    const int primaryClears = primaryTargetLevel.empty()
        ? 0
        : GetMapInt(save.clearedLevels, primaryTargetLevel, 0);
    const bool hasStats = !primaryTargetLevel.empty() &&
        GetMapInt(save.materials, "stats_recorded:" + primaryTargetLevel, 0) > 0;

    const bool alreadyCompleted =
        GetSettingFlag(save, "task_completed:" + taskId) || IsTaskClaimed(save, taskId);

    result.reserve(task->requirements.size());
    // Upstream objects/obj_task_manager/Create_0.gml:154-168: single_game challenge tasks
    // reset all sub-progress to 0 unless every sub-requirement was satisfied in one battle
    // settlement (RecordBattleChallengeStats -> task_completed:<id>), preventing cross-battle
    // Town unequip / deck-swap cheese.
    if (!alreadyCompleted && task->singleGame) {
        for (const auto& req : task->requirements) {
            if (req.type == "cat_loss") {
                result.emplace_back(0, 1);
            } else {
                result.emplace_back(0, req.require);
            }
        }
        return result;
    }

    for (const auto& req : task->requirements) {
        if (alreadyCompleted) {
            if (req.type == "cat_loss") {
                result.emplace_back(1, 1);
            } else {
                result.emplace_back(req.require, req.require);
            }
            continue;
        }
        int cur = 0;
        const int target = req.require;

        if (req.type == "level_complete") {
            cur = std::min(target, GetMapInt(save.clearedLevels, req.targetLevel, 0));
        } else if (req.type == "card_upgrade") {
            if (req.targetCardLevel <= kMaxCardStarLevel) {
                int count = 0;
                for (const auto& oc : save.cards) {
                    if (GetCardMaxStar(save, oc.id) >= req.targetCardLevel) ++count;
                }
                cur = std::min(target, count);
            }
        } else if (req.type == "flame_left") {
            if (primaryClears > 0 && target > 0) {
                if (hasStats) {
                    cur = std::min(target, GetMapInt(save.materials, "best_flame:" + primaryTargetLevel, 0));
                } else {
                    cur = target;
                }
            }
        } else if (req.type == "cat_loss") {
            if (primaryClears > 0) {
                const int minLoss = GetMapInt(save.materials, "min_cat_loss:" + primaryTargetLevel, 0);
                cur = (!hasStats || minLoss <= req.require) ? 1 : 0;
                result.emplace_back(cur, 1);
                continue;
            }
            result.emplace_back(0, 1);
            continue;
        } else if (req.type == "card_loss") {
            if (primaryClears > 0) {
                const int minLoss = GetMapInt(save.materials, "min_card_loss:" + primaryTargetLevel, 0);
                cur = (!hasStats || minLoss <= req.require) ? req.require : 0;
            }
        } else if (req.type == "time_limit") {
            if (primaryClears > 0 && req.require > 0) {
                const int minTime = GetMapInt(save.materials, "min_clear_time:" + primaryTargetLevel, req.require);
                cur = (!hasStats || minTime <= req.require) ? req.require : 0;
            }
        } else if (req.type == "weapon_limit") {
            const bool noWeaponNow = GetEquippedWeaponInSlot(save, "main_weapon").empty() &&
                GetEquippedWeaponInSlot(save, "secondary_weapon").empty() &&
                GetEquippedWeaponInSlot(save, "super_weapon").empty();
            const bool recordedNoWeapon = GetSettingFlag(save, "no_weapon_clear:" + primaryTargetLevel);
            cur = (primaryClears > 0 && (noWeaponNow || recordedNoWeapon || !hasStats)) ? req.require : 0;
        } else if (req.type == "slot_limit") {
            const bool okSlots = save.activeDeck.empty() || static_cast<int>(save.activeDeck.size()) <= req.require;
            cur = (primaryClears > 0 && okSlots) ? req.require : 0;
        } else if (req.type == "card_type_limit") {
            bool violated = false;
            for (const auto& cid : save.activeDeck) {
                if (MatchesProhibitedCardType(cid, req.limitCardType)) {
                    violated = true;
                    break;
                }
            }
            cur = (primaryClears > 0 && !violated) ? req.require : 0;
        } else if (req.type == "card_progress_limit") {
            bool violated = false;
            for (const auto& cid : save.activeDeck) {
                if (const OwnedCardSave* oc = FindOwnedCard(save, cid)) {
                    if (oc->star > req.cardLevelLimit || oc->shape > req.cardShapeLimit ||
                        oc->skill > req.cardSkillLimit) {
                        violated = true;
                        break;
                    }
                }
            }
            cur = (primaryClears > 0 && !violated) ? req.require : 0;
        }

        result.emplace_back(cur, target);
    }
    return result;
}

bool ProgressionSystem::IsTaskCompletable(const SaveData& save, const std::string& taskId) const {
    const TaskDef* task = FindTask(taskId);
    if (!task || IsTaskClaimed(save, taskId)) return false;

    // Unreleased placeholder tasks (e.g. hamburger_king_star / 20-star card_upgrade_16 with 0 rewards)
    bool hasAnyNonZeroReward = false;
    for (const auto& rw : task->rewards) {
        if (rw.amount > 0) {
            hasAnyNonZeroReward = true;
            break;
        }
    }
    if (!hasAnyNonZeroReward && !task->rewards.empty()) return false;

    const auto prog = GetTaskRequirementProgress(save, taskId);
    if (prog.size() != task->requirements.size()) return false;
    for (size_t i = 0; i < prog.size(); ++i) {
        if (task->requirements[i].type == "time_limit" && task->requirements[i].require <= 0) {
            return false;
        }
        if (prog[i].first < prog[i].second) {
            return false;
        }
    }
    return true;
}

bool ProgressionSystem::EvaluateAndClaimTask(SaveData& save, const std::string& taskId) const {
    const TaskDef* task = FindTask(taskId);
    if (!task || !IsTaskCompletable(save, taskId)) return false;

    int explicitExp = 0;
    for (const auto& rw : task->rewards) {
        if (rw.amount <= 0) continue;
        if (rw.type == "gold") {
            save.gold += rw.amount;
        } else if (rw.type == "item") {
            AddMaterial(save, rw.itemId, rw.amount);
        } else if (rw.type == "exp") {
            explicitExp += rw.amount;
        }
    }
    if (explicitExp > 0) {
        AddPlayerExp(save, explicitExp);
        SyncLevelGatedTaskHeads(save, tasks_);
    }

    save.settings["task_unlocked:" + taskId] = true;
    save.settings["task_completed:" + taskId] = true;
    save.settings["task_claimed:" + taskId] = true;
    if (!task->taskUnlock.empty() && task->taskUnlock != "none") {
        save.settings["task_unlocked:" + task->taskUnlock] = true;
    }
    return true;
}

int ProgressionSystem::ComputeTaskTipMode(const SaveData& save) const {
    bool hasNew = false;
    bool hasCompleted = false;
    for (const auto& task : tasks_) {
        if (!IsTaskUnlocked(save, task.id) || IsTaskClaimed(save, task.id)) continue;
        if (IsTaskCompletable(save, task.id)) {
            hasCompleted = true;
        } else if (!IsTaskViewed(save, task.id)) {
            hasNew = true;
        }
    }
    if (hasNew) return 1;
    if (hasCompleted) return 2;
    return 0;
}

std::array<bool, 3> ProgressionSystem::ComputeTaskCategoryRedDots(const SaveData& save) const {
    std::array<bool, 3> dots{{false, false, false}};
    for (const auto& task : tasks_) {
        if (!IsTaskUnlocked(save, task.id) || IsTaskClaimed(save, task.id)) continue;
        if (IsTaskViewed(save, task.id) && !IsTaskCompletable(save, task.id)) continue;
        int idx = -1;
        if (task.type == "main_task") idx = 0;
        else if (task.type == "side_task") idx = 1;
        else if (task.type == "challenge_task") idx = 2;
        if (idx >= 0) dots[static_cast<size_t>(idx)] = true;
    }
    return dots;
}

// ============================================================================
// 9. Map Unlocking, Deck Builder & Battle Victory Settlement
// ============================================================================

int ProgressionSystem::ExpRequiredForNextLevel(int currentLevel) {
    const int lv = std::max(1, currentLevel);
    return 100 + (lv - 1) * 80;
}

bool ProgressionSystem::AddPlayerExp(SaveData& save, int expDelta) {
    if (expDelta <= 0) return false;
    if (save.playerLevel < 1) save.playerLevel = 1;
    if (save.playerExp < 0) save.playerExp = 0;

    save.playerExp += expDelta;
    bool leveledUp = false;
    while (save.playerLevel < kMaxPlayerLevel) {
        const int need = ExpRequiredForNextLevel(save.playerLevel);
        if (save.playerExp < need) break;
        save.playerExp -= need;
        ++save.playerLevel;
        leveledUp = true;
    }
    return leveledUp;
}

bool ProgressionSystem::IsMapUnlocked(const SaveData& save, const std::string& mapId) const {
    if (GetSettingFlag(save, "showcase_sandbox")) return true;
    // Matches obj_world_map_menu/Create_0.gml & obj_camp_port_menu/Create_0.gml 1:1.
    if (mapId == "delicious_island") return true;
    if (mapId == "tower_cake") {
        return save.playerLevel >= 8 || GetMapInt(save.clearedLevels, "temple", 0) > 0;
    }
    if (mapId == "undersea_vortex" || mapId == "explore_camp" ||
        mapId == "desert_trip" || mapId == "thunder_snowy") {
        return save.playerLevel >= 20;
    }
    if (mapId == "volcanic_island") {
        return save.playerLevel >= 21 || GetMapInt(save.clearedLevels, "abyss", 0) > 0;
    }
    if (mapId == "volcanic_ruins") {
        return save.playerLevel >= 36;
    }
    if (mapId == "floating_island") {
        return save.playerLevel >= 41 || GetMapInt(save.clearedLevels, "snowcap_volcano", 0) > 0;
    }
    return true;
}

bool ProgressionSystem::IsLevelNodeUnlocked(
    const SaveData& save,
    const std::string& mapId,
    const std::string& levelId,
    const DataCatalog& catalog
) const {
    if (GetSettingFlag(save, "showcase_sandbox")) return true;
    if (levelId == "camp_shop" || levelId == "camp_port") return IsMapUnlocked(save, mapId);
    if (GetMapInt(save.clearedLevels, levelId, 0) > 0) return true;
    if (!IsMapUnlocked(save, mapId)) return false;

    if (const MapNodeMeta* meta = FindMapNodeMeta(levelId)) {
        if (save.playerLevel < meta->playerLevelRequire) return false;
        for (const auto& pre : meta->preLevelRequires) {
            if (!pre.empty() && pre != "none" && GetMapInt(save.clearedLevels, pre, 0) <= 0) {
                return false;
            }
        }
        return true;
    }

    if (const WorldMapDef* wm = catalog.FindMap(mapId)) {
        for (const auto& lv : wm->levels) {
            if (lv.id == levelId) {
                return save.playerLevel >= lv.playerLevelRequire;
            }
        }
    }
    return true;
}

std::vector<CardSlotSelection> ProgressionSystem::BuildBattleDeckSlots(
    const SaveData& save,
    const DataCatalog& catalog
) const {
    std::vector<CardSlotSelection> slots;
    const int maxSlots = GetMaxDeckSlots(save);
    const CookbookBonuses cb = ComputeCookbookBonuses(save);

    for (const auto& cardId : save.activeDeck) {
        if (static_cast<int>(slots.size()) >= maxSlots) break;
        const CardDef* baseDef = catalog.FindCard(cardId);
        if (!baseDef) continue;

        const OwnedCardSave* owned = FindOwnedCard(save, cardId);
        const int maxAllowedShape = baseDef->shapes.empty() ? 0 : static_cast<int>(baseDef->shapes.size()) - 1;
        const int star = owned ? std::clamp(owned->star, 0, kMaxCardStarLevel) : 0;
        const int shape = owned ? std::clamp(owned->shape, 0, maxAllowedShape) : 0;

        const CardDef modDef = cb.ApplyToCardDef(*baseDef);
        const int maxCd = modDef.GetShape(shape).cooldown[static_cast<size_t>(star)];

        int skill = owned ? std::clamp(owned->skill, 0, 8) : 0;
        if (skill == 0) {
            const int matSkill = GetMapInt(save.materials, "pc_card_skill:" + cardId, 0);
            if (matSkill > 0) {
                skill = std::clamp(matSkill, 0, 8);
            }
        }

        CardSlotSelection sel{};
        sel.cardId = cardId;
        sel.shape = shape;
        sel.star = star;
        sel.gemId = owned ? owned->gemId : 0;
        sel.attireId = owned ? owned->attireId : 0;
        sel.cooldownRemaining = 0;
        sel.maxCooldown = maxCd;
        sel.skill = skill;
        slots.push_back(std::move(sel));
    }
    return slots;
}

LevelVictorySummary ProgressionSystem::ApplyLevelVictoryRewards(
    SaveData& save,
    const std::string& mapId,
    const std::string& levelId,
    bool isFirstClear
) const {
    LevelVictorySummary summary{};
    if (levelId.empty()) return summary;

    summary.applied = true;
    save.clearedLevels[levelId] = std::max(0, GetMapInt(save.clearedLevels, levelId, 0)) + 1;

    const int tier = ChapterTierMultiplier(mapId);
    const MapNodeMeta* meta = FindMapNodeMeta(levelId);

    // 1. Apply authentic level_data rewards (or chapter-scaled fallback if mock FS had no level_data)
    if (meta && meta->hasParsedDropTable) {
        const LevelDropTable& drops = isFirstClear ? meta->firstClearDrops : meta->repeatDrops;
        if (drops.gold > 0) {
            save.gold += drops.gold;
            summary.goldGranted += drops.gold;
        }
        for (const auto& item : drops.items) {
            AddMaterial(save, item.first, item.second);
            summary.grantedMaterials[item.first] += item.second;
            if (item.first == "less_camp_coin" || item.first == "camp_coin") {
                summary.campCurrencyGranted += item.second;
            }
        }
        // Apply skill_level cap upgrade BEFORE card_unlock so all existing & newly unlocked
        // cards promote to maxSkillLevel (obj_battle_pause_manager/Step_2.gml:57-77).
        if (drops.skillLevelUnlock > save.maxSkillLevel) {
            save.maxSkillLevel = std::clamp(drops.skillLevelUnlock, 0, 8);
            for (auto& oc : save.cards) {
                oc.skill = std::max(oc.skill, save.maxSkillLevel);
                save.materials["pc_card_skill:" + oc.id] = oc.skill;
            }
        }
        const int initSkill = std::clamp(save.maxSkillLevel, 0, 8);
        for (const auto& cid : drops.cardUnlocks) {
            const int maxSh = cardMaxShapeByCatalog_.count(cid) ? cardMaxShapeByCatalog_.find(cid)->second : kMaxCardShapeIndex;
            const int pendingSh = std::clamp(GetMapInt(save.materials, "unlocked_shape:" + cid, 0), 0, maxSh);
            if (!FindOwnedCard(save, cid)) {
                OwnedCardSave oc{};
                oc.id = cid;
                oc.star = 0;
                oc.maxShape = pendingSh;
                oc.shape = pendingSh;
                oc.skill = initSkill;
                save.materials["unlocked_star:" + cid] = 0;
                save.pcMeta["pc_card_max_level:" + cid] = "0";
                save.materials["unlocked_shape:" + cid] = pendingSh;
                save.materials["pc_card_skill:" + cid] = initSkill;
                save.cards.push_back(std::move(oc));
                summary.unlockedCards.push_back(cid);
            }
        }
        for (const auto& wid : drops.weaponUnlocks) {
            if (UnlockWeapon(save, wid)) {
                summary.unlockedWeapons.push_back(wid);
            }
        }
        for (const auto& gid : drops.gemUnlocks) {
            if (UnlockGem(save, gid, 0)) {
                summary.unlockedGems.push_back(gid);
            }
        }
        if (drops.playerLevelUnlock > save.playerLevel) {
            save.playerLevel = std::min(kMaxPlayerLevel, drops.playerLevelUnlock);
            summary.leveledUp = true;
        }
    } else {
        const int fallbackGold = (isFirstClear ? 1000 : 400) * tier;
        save.gold += fallbackGold;
        summary.goldGranted += fallbackGold;
        const std::string spiceId = (tier <= 1) ? "natural_spices" : ((tier <= 3) ? "secret_spices" : "royal_spices");
        const int spiceAmt = isFirstClear ? (15 * tier) : (8 * tier);
        AddMaterial(save, spiceId, spiceAmt);
        summary.grantedMaterials[spiceId] += spiceAmt;
    }

    // 1b. First-clear +1 deck slot on the 7 upstream slot-reward levels, plus shovel & crown upgrades
    // (obj_battle_pause_manager/Create_0.gml:9 & Step_2.gml:33-53).
    if (isFirstClear) {
        if (IsSlotUnlockRewardLevel(levelId)) {
            SetMaxDeckSlots(save, std::min(kAbsoluteMaxDeckSlots, GetMaxDeckSlots(save) + 1));
        }
        if (levelId == "abyss" &&
            static_cast<int>(GetShovelLevel(save)) < static_cast<int>(ShovelLevel::Copper)) {
            SetShovelLevel(save, ShovelLevel::Copper);
        } else if (levelId == "macchiato_port" &&
                   static_cast<int>(GetShovelLevel(save)) < static_cast<int>(ShovelLevel::Silver)) {
            SetShovelLevel(save, ShovelLevel::Silver);
        } else if (levelId == "snowcap_volcano" &&
                   static_cast<int>(GetShovelLevel(save)) < static_cast<int>(ShovelLevel::Gold)) {
            SetShovelLevel(save, ShovelLevel::Gold);
        }
        if (levelId == "tower_cake_35_3") {
            save.pcMeta["pc_player_crown_version"] = "3.2.0.0";
        }
    }

    // 2. Apply maps.json node evolution rewards (Magic Tower Cake 1转/2转 unlocks!)
    if (meta && !meta->shapeRewards.empty()) {
        const int initSkill = std::clamp(save.maxSkillLevel, 0, 8);
        for (const auto& sr : meta->shapeRewards) {
            int maxAllowedShape = kMaxCardShapeIndex;
            auto shIt = cardMaxShapeByCatalog_.find(sr.cardId);
            if (shIt != cardMaxShapeByCatalog_.end()) {
                maxAllowedShape = shIt->second;
            }
            const int targetSh = std::clamp(sr.targetShape, 0, maxAllowedShape);
            save.materials["unlocked_shape:" + sr.cardId] = std::max(
                GetMapInt(save.materials, "unlocked_shape:" + sr.cardId, 0), targetSh);

            if (OwnedCardSave* existing = FindOwnedCardMutable(save, sr.cardId)) {
                if (targetSh > existing->maxShape) {
                    existing->maxShape = targetSh;
                    existing->shape = targetSh;
                    summary.evolvedCards.push_back(sr.cardId);
                }
            } else if (!sr.cardId.empty()) {
                OwnedCardSave newCard{};
                newCard.id = sr.cardId;
                newCard.star = 0;
                newCard.maxShape = targetSh;
                newCard.shape = targetSh;
                newCard.skill = initSkill;
                save.materials["unlocked_star:" + sr.cardId] = 0;
                save.pcMeta["pc_card_max_level:" + sr.cardId] = "0";
                save.materials["pc_card_skill:" + sr.cardId] = initSkill;
                save.cards.push_back(std::move(newCard));
                summary.unlockedCards.push_back(sr.cardId);
                if (targetSh > 0) {
                    summary.evolvedCards.push_back(sr.cardId);
                }
            }
        }
    }

    // 3. Key story/elite boss kill flags & Lv.6 -> Lv.7 Temple unlock
    // (obj_mario_mouse/Destroy_0.gml + obj_arno/Destroy_0.gml + obj_battle_pause_manager/Step_2.gml:39-41).
    if (levelId == "cookie_island" || levelId == "salad_island_land" ||
        levelId == "salad_island_water" || levelId == "temple") {
        save.settings["pc_mario_mouse_killed"] = true;
    }
    if (levelId == "mousse_island" || levelId == "champagne_island_land" ||
        levelId == "champagne_island_water" || levelId == "temple" || levelId == "abyss") {
        save.settings["pc_arno_killed"] = true;
    }
    if (levelId == "champagne_island_water" || levelId == "temple" || levelId == "abyss" ||
        mapId == "tower_cake" || mapId == "volcanic_ruins" || mapId == "undersea_vortex" ||
        levelId.rfind("temple", 0) == 0 || levelId.rfind("abyss", 0) == 0 ||
        levelId.rfind("tower_cake", 0) == 0) {
        save.eliteUnlocked = true;
    }
    if (save.eliteUnlocked &&
        GetSettingFlag(save, "pc_mario_mouse_killed") &&
        GetSettingFlag(save, "pc_arno_killed") &&
        save.playerLevel < 7) {
        save.playerLevel = 7;
        summary.leveledUp = true;
    }

    // 4. Sync Lv.20 / Lv.36 chapter task heads (no synthetic battle EXP in upstream v3.2.0,
    // preventing early level-skipping past story gates).
    SyncLevelGatedTaskHeads(save, tasks_);
    summary.expGranted = 0;
    summary.newPlayerLevel = save.playerLevel;
    return summary;
}

// ============================================================================
// 10. Laboratory Custom / Workshop JSON Level Loader
// ============================================================================

bool ProgressionSystem::LoadCustomLevelFromJson(
    const std::string& rawJsonBytes,
    const DataCatalog& catalog,
    LevelConfig& outCfg,
    std::string* errOut
) const {
    if (rawJsonBytes.empty()) {
        if (errOut) *errOut = "Empty custom level JSON";
        return false;
    }

    JsonValue root;
    if (!ParseJsonLenient(rawJsonBytes.data(), rawJsonBytes.size(), root, errOut)) {
        return false;
    }
    if (!root.IsObject()) {
        if (errOut) *errOut = "Custom level JSON root must be an object";
        return false;
    }

    const JsonValue* mapArr = root.Get("map");
    const JsonValue* wavesArr = root.Get("waves");
    if ((!mapArr || !mapArr->IsArray()) && (!wavesArr || !wavesArr->IsArray())) {
        if (errOut) *errOut = "Custom level JSON must define 'map' or 'waves' array";
        return false;
    }

    outCfg = LevelConfig{};
    const JsonValue* verVal = root.Get("version");
    const bool isRealVersion = (verVal != nullptr && verVal->IsNumber());
    const double versionNum = isRealVersion ? verVal->AsDouble(1.5) : 1.5;
    if (isRealVersion) {
        char vbuf[32];
        std::snprintf(vbuf, sizeof(vbuf), "%.3g", versionNum);
        outCfg.version = vbuf;
    } else {
        outCfg.version = root.GetString("version", "1.5");
    }
    const std::string dispName = root.GetString("display_name");
    outCfg.levelName = !dispName.empty() ? dispName : root.GetString("level_name", "实验室工坊关卡");

    const std::string tf = root.GetString("level_time_feature", "daytime");
    if (tf == "night") outCfg.timeFeature = LevelTimeFeature::Night;
    else if (tf == "fog") outCfg.timeFeature = LevelTimeFeature::Fog;
    else if (tf == "sandstorm") outCfg.timeFeature = LevelTimeFeature::Sandstorm;
    else outCfg.timeFeature = LevelTimeFeature::Daytime;

    outCfg.mapSprite = root.GetString("map_sprite", "spr_cookie_island");
    if (outCfg.mapSprite.empty() || outCfg.mapSprite[0] == '.') {
        outCfg.mapSprite = "spr_cookie_island";
    }
    outCfg.timeLimitSec = std::max(0.0f, root.GetFloat("time_limit", 0.0f));
    outCfg.mapCols = std::clamp(root.GetInt("map_cols", 9), 1, 15);
    outCfg.mapRows = std::clamp(root.GetInt("map_rows", 7), 1, 10);
    outCfg.startingFlame = std::max(0, root.GetInt("starting_flame", root.GetInt("initial_energy", 100)));
    outCfg.firstWaveDelaySec = std::max(1.0f, root.GetFloat("first_wave_delay", root.GetFloat("prepare_time", 20.0f)));
    outCfg.totalWaves = std::max(1, root.GetInt("total_waves", 1));
    outCfg.eliteWave = root.GetInt("elite_wave", 2);
    const int explicitBossWave = root.GetInt("boss_wave", 0);
    outCfg.bossWave = explicitBossWave;

    const float rawHpMod = root.GetFloat("hp_modify", 1.0f);
    const float hpModify = (rawHpMod > 0.01f) ? rawHpMod : 1.0f;

    auto parseWaveFrames = [](float rawVal, int fallbackFrames) -> int {
        if (rawVal <= 0.0f) return fallbackFrames;
        if (rawVal >= 60.0f) return static_cast<int>(std::lround(rawVal));
        return static_cast<int>(std::lround(rawVal * static_cast<float>(kLogicFramesPerSec)));
    };
    outCfg.minWaveFrames = parseWaveFrames(root.GetFloat("min_wave_time", -1.0f), 240);
    outCfg.maxWaveFrames = parseWaveFrames(root.GetFloat("max_wave_time", -1.0f), 1500);
    const float hpRatioRaw = root.GetFloat("hp_ratio", 0.2f);
    outCfg.hpRatio = hpRatioRaw > 0.0f ? hpRatioRaw : 0.2f;

    // Initialize grid
    outCfg.grid.assign(
        static_cast<size_t>(outCfg.mapRows),
        std::vector<CellInitConfig>(static_cast<size_t>(outCfg.mapCols))
    );
    if (mapArr && mapArr->IsArray()) {
        const size_t rCount = std::min(mapArr->arrVal.size(), static_cast<size_t>(outCfg.mapRows));
        for (size_t r = 0; r < rCount; ++r) {
            const JsonValue& rowVal = mapArr->arrVal[r];
            if (!rowVal.IsArray()) continue;
            const size_t cCount = std::min(rowVal.arrVal.size(), static_cast<size_t>(outCfg.mapCols));
            for (size_t c = 0; c < cCount; ++c) {
                const JsonValue& cellVal = rowVal.arrVal[c];
                CellInitConfig& cell = outCfg.grid[r][c];
                cell.terrain = ParseCustomTerrain(cellVal.GetString("type", "normal"));
                FillStringVec(cellVal.Get("plant"), cell.initialPlants);
                FillStringVec(cellVal.Get("object"), cell.initialObjects);
            }
        }
    }

    // Parse waves & subwaves
    if (wavesArr && wavesArr->IsArray()) {
        outCfg.waves.reserve(wavesArr->arrVal.size());
        int waveSeq = 1;
        for (const auto& wVal : wavesArr->arrVal) {
            WaveConfig wc{};
            wc.waveIndex = waveSeq;
            wc.isElite = wVal.GetBool("elite_wave", false) || (waveSeq == outCfg.eliteWave);
            wc.bossId = wVal.GetString("boss");
            wc.boss2Id = wVal.GetString("boss2");
            wc.isBoss = wVal.GetBool("boss_wave", false) ||
                        (!wc.bossId.empty() &&
                         ((explicitBossWave > 0 && waveSeq == explicitBossWave) ||
                          catalog.FindBoss(wc.bossId) != nullptr));
            const float b1 = wVal.GetFloat("boss_1_hp_modify", 1.0f);
            wc.boss1HpModify = b1 > 0.01f ? b1 : 1.0f;
            const float b2 = wVal.GetFloat("boss_2_hp_modify", 1.0f);
            wc.boss2HpModify = b2 > 0.01f ? b2 : 1.0f;

            if (const JsonValue* swArr = wVal.Get("subwaves"); swArr && swArr->IsArray()) {
                for (size_t swi = 0; swi < swArr->arrVal.size(); ++swi) {
                    const JsonValue& swVal = swArr->arrVal[swi];
                    SubWaveConfig swc{};
                    const float localMin = swVal.GetFloat("local_min_wave_time", -1.0f);
                    const float localMax = swVal.GetFloat("local_max_wave_time", -1.0f);
                    swc.minWaveFrames = (localMin > 0.0f)
                        ? parseWaveFrames(localMin, outCfg.minWaveFrames)
                        : outCfg.minWaveFrames;
                    swc.maxWaveFrames = (localMax > 0.0f)
                        ? parseWaveFrames(localMax, outCfg.maxWaveFrames)
                        : outCfg.maxWaveFrames;
                    swc.delayFrames = swc.maxWaveFrames;

                    if (swi == 0 && wc.isBoss && !wc.bossId.empty()) {
                        EnemySpawnEntry bossSpawn{};
                        bossSpawn.enemyId = wc.bossId;
                        bossSpawn.row = outCfg.mapRows / 2;
                        bossSpawn.hpMultiplier = wc.boss1HpModify;
                        bossSpawn.isBoss = true;
                        swc.spawns.push_back(std::move(bossSpawn));
                        if (!wc.boss2Id.empty()) {
                            swc.spawns.push_back({wc.boss2Id, -1, 0, wc.boss2HpModify, true});
                        }
                    }

                    if (const JsonValue* eArr = swVal.Get("enemy_list"); eArr && eArr->IsArray()) {
                        for (const auto& eVal : eArr->arrVal) {
                            EnemySpawnEntry se{};
                            se.enemyId = eVal.GetString("type", eVal.GetString("id"));
                            const int rawRow = eVal.GetInt("row", -1);
                            se.row = (rawRow > 0) ? (rawRow - 1) : -1;
                            se.delayFrames = std::max(0, eVal.GetInt("delay", 0));
                            se.isBoss = eVal.GetBool("is_boss", false) || (catalog.FindBoss(se.enemyId) != nullptr);
                            const float baseMod = se.isBoss ? 1.0f : hpModify;
                            se.hpMultiplier = baseMod * std::max(0.1f, eVal.GetFloat("hp_multiplier", 1.0f));
                            if (!se.enemyId.empty()) {
                                swc.spawns.push_back(std::move(se));
                            }
                        }
                    }

                    if (!swc.spawns.empty()) {
                        wc.subwaves.push_back(std::move(swc));
                    }
                }
            } else if (!wc.bossId.empty()) {
                SubWaveConfig swc{};
                swc.minWaveFrames = outCfg.minWaveFrames;
                swc.maxWaveFrames = outCfg.maxWaveFrames;
                swc.delayFrames = outCfg.maxWaveFrames;
                swc.spawns.push_back({wc.bossId, outCfg.mapRows / 2, 0, wc.boss1HpModify, true});
                if (!wc.boss2Id.empty()) {
                    swc.spawns.push_back({wc.boss2Id, -1, 0, wc.boss2HpModify, true});
                }
                wc.isBoss = true;
                wc.subwaves.push_back(std::move(swc));
            }

            if (!wc.subwaves.empty()) {
                outCfg.waves.push_back(std::move(wc));
            }
            ++waveSeq;
        }
        if (!outCfg.waves.empty()) {
            outCfg.totalWaves = static_cast<int>(outCfg.waves.size());
            if (outCfg.bossWave <= 0) {
                for (size_t wi = 0; wi < outCfg.waves.size(); ++wi) {
                    if (outCfg.waves[wi].isBoss) {
                        outCfg.bossWave = static_cast<int>(wi + 1);
                        break;
                    }
                }
            }
        }
    }

    return true;
}

std::string ProgressionSystem::BuildSampleLaboratoryLevelJson() {
    return R"JSON({
  "version": 1.5,
  "level_name": "lab_workshop_showcase",
  "display_name": "实验室工坊：全明星试炼",
  "author": "FVM HarmonyOS Workshop",
  "desc": "自定义JSON关卡试炼：水陆混合防线迎战精锐鼠军与神殿BOSS！",
  "level_time_feature": "daytime",
  "map_sprite": "spr_salad_island_water",
  "map_cols": 9,
  "map_rows": 7,
  "starting_flame": 450,
  "first_wave_delay": 10,
  "total_waves": 3,
  "elite_wave": 2,
  "boss_wave": 3,
  "hp_modify": 1.0,
  "min_wave_time": 240,
  "max_wave_time": 1500,
  "map": [
    [{"type":"normal"},{"type":"normal"},{"type":"normal"},{"type":"normal"},{"type":"normal"},{"type":"normal"},{"type":"normal"},{"type":"normal"},{"type":"normal"}],
    [{"type":"normal"},{"type":"normal"},{"type":"normal"},{"type":"normal"},{"type":"normal"},{"type":"normal"},{"type":"normal"},{"type":"normal"},{"type":"normal"}],
    [{"type":"water","plant":["wooden_plate"]},{"type":"water","plant":["wooden_plate"]},{"type":"water"},{"type":"water"},{"type":"water"},{"type":"water"},{"type":"water"},{"type":"water"},{"type":"water"}],
    [{"type":"water","plant":["wooden_plate"]},{"type":"water","plant":["wooden_plate"]},{"type":"water"},{"type":"water"},{"type":"water"},{"type":"water"},{"type":"water"},{"type":"water"},{"type":"water"}],
    [{"type":"water","plant":["wooden_plate"]},{"type":"water","plant":["wooden_plate"]},{"type":"water"},{"type":"water"},{"type":"water"},{"type":"water"},{"type":"water"},{"type":"water"},{"type":"water"}],
    [{"type":"normal"},{"type":"normal"},{"type":"normal"},{"type":"normal"},{"type":"normal"},{"type":"normal"},{"type":"normal"},{"type":"normal"},{"type":"normal"}],
    [{"type":"normal"},{"type":"normal"},{"type":"normal"},{"type":"normal"},{"type":"normal"},{"type":"normal"},{"type":"normal"},{"type":"normal"},{"type":"normal"}]
  ],
  "waves": [
    {
      "boss_wave": false,
      "subwaves": [
        {"enemy_list": [{"type":"normal_mouse","row":1},{"type":"paper_boat_mouse","row":4},{"type":"skateboard_mouse","row":7}]}
      ]
    },
    {
      "boss_wave": false,
      "subwaves": [
        {"enemy_list": [{"type":"football_fan_mouse","row":2},{"type":"diver_mouse","row":3},{"type":"landlady_mouse","row":6},{"type":"iron_pan_mouse","row":7}]}
      ]
    },
    {
      "boss_wave": true,
      "boss": "mario_mouse",
      "subwaves": [
        {"enemy_list": [{"type":"ninja_mouse","row":1},{"type":"frog_prince_mouse","row":4},{"type":"repairman_mouse","row":6}]}
      ]
    }
  ]
})JSON";
}

// ============================================================================
// 11. Stage 6A: Original metadata, settings & 6 custom decks (pcMeta)
// ============================================================================

std::string ProgressionSystem::GetPlayerName(const SaveData& save) const {
    auto it = save.pcMeta.find("pc_player_name");
    if (it != save.pcMeta.end() && !it->second.empty()) {
        return it->second;
    }
    return "Player";
}

void ProgressionSystem::SetPlayerName(SaveData& save, const std::string& name) const {
    std::string value = name.empty() ? std::string("Player") : name;
    if (value.size() > 16) value.resize(16);
    save.pcMeta["pc_player_name"] = value;
}

uint64_t ProgressionSystem::GetPlayerTotalTimeFrames(const SaveData& save) const {
    auto it = save.pcMeta.find("pc_player_total_time");
    if (it == save.pcMeta.end() || it->second.empty()) return 0;
    char* end = nullptr;
    const unsigned long long v = std::strtoull(it->second.c_str(), &end, 10);
    if (end == it->second.c_str()) return 0;
    return static_cast<uint64_t>(v);
}

void ProgressionSystem::SetPlayerTotalTimeFrames(SaveData& save, uint64_t frames) const {
    save.pcMeta["pc_player_total_time"] = std::to_string(frames);
}

ShovelLevel ProgressionSystem::GetShovelLevel(const SaveData& save) const {
    auto it = save.pcMeta.find("pc_item_shovel");
    if (it == save.pcMeta.end()) return ShovelLevel::Normal;
    return ShovelKeyToLevel(it->second);
}

std::string ProgressionSystem::GetShovelLevelKey(const SaveData& save) const {
    return ShovelLevelToKey(GetShovelLevel(save));
}

std::string ProgressionSystem::GetShovelSpriteName(const SaveData& save) const {
    switch (GetShovelLevel(save)) {
        case ShovelLevel::Copper: return "spr_copper_shovel";
        case ShovelLevel::Silver: return "spr_silver_shovel";
        case ShovelLevel::Gold: return "spr_gold_shovel";
        case ShovelLevel::Normal:
        default: return "spr_shovel";
    }
}

float ProgressionSystem::GetShovelFlameRecoveryRatio(const SaveData& save) const {
    switch (GetShovelLevel(save)) {
        case ShovelLevel::Copper: return 0.10f;
        case ShovelLevel::Silver: return 0.25f;
        case ShovelLevel::Gold: return 0.50f;
        case ShovelLevel::Normal:
        default: return 0.0f;
    }
}

void ProgressionSystem::SetShovelLevel(SaveData& save, ShovelLevel level) const {
    save.pcMeta["pc_item_shovel"] = ShovelLevelToKey(level);
}

void ProgressionSystem::SetShovelLevelKey(SaveData& save, const std::string& levelKey) const {
    save.pcMeta["pc_item_shovel"] = ShovelLevelToKey(ShovelKeyToLevel(levelKey));
}

int ProgressionSystem::GetGameDifficulty(const SaveData& save) const {
    auto it = save.pcMeta.find("pc_difficulty");
    if (it == save.pcMeta.end() || it->second.empty()) return 1;
    const int v = ParseIntSafe(it->second, 1);
    return std::clamp(v, 0, 3);
}

void ProgressionSystem::SetGameDifficulty(SaveData& save, int difficulty) const {
    save.pcMeta["pc_difficulty"] = std::to_string(std::clamp(difficulty, 0, 3));
}

std::string ProgressionSystem::GetDifficultyName(int difficulty) const {
    switch (std::clamp(difficulty, 0, 3)) {
        case 0: return "美味级";
        case 1: return "火山级";
        case 2: return "浮空级";
        case 3: return "星际级";
        default: return "火山级";
    }
}

bool ProgressionSystem::IsHighFpsInterpEnabled(const SaveData& save) const {
    return GetConfigFlag(save, "cfg_high_fps_interp", true);
}

void ProgressionSystem::SetHighFpsInterpEnabled(SaveData& save, bool enabled) const {
    SetConfigFlag(save, "cfg_high_fps_interp", enabled);
}

bool ProgressionSystem::GetConfigFlag(const SaveData& save, const std::string& key, bool defaultVal) const {
    auto it = save.pcMeta.find(key);
    if (it == save.pcMeta.end()) {
        if (key == "cfg_card_hp_bar") {
            auto modeIt = save.pcMeta.find("cfg_hp_bar_mode");
            if (modeIt != save.pcMeta.end() && !modeIt->second.empty()) {
                return ParseIntSafe(modeIt->second, 0) >= 1;
            }
        } else if (key == "cfg_enemy_hp_bar") {
            auto modeIt = save.pcMeta.find("cfg_hp_bar_mode");
            if (modeIt != save.pcMeta.end() && !modeIt->second.empty()) {
                return ParseIntSafe(modeIt->second, 0) >= 2;
            }
        }
        return defaultVal;
    }
    const std::string& v = it->second;
    if (v == "1" || v == "true" || v == "True" || v == "TRUE") return true;
    if (v == "0" || v == "false" || v == "False" || v == "FALSE") return false;
    return defaultVal;
}

void ProgressionSystem::SetConfigFlag(SaveData& save, const std::string& key, bool value) const {
    if (key.empty()) return;
    save.pcMeta[key] = value ? "1" : "0";
}

int ProgressionSystem::GetConfigInt(const SaveData& save, const std::string& key, int defaultVal) const {
    auto it = save.pcMeta.find(key);
    if (it == save.pcMeta.end() || it->second.empty()) {
        if (key == "cfg_ui_anim") {
            auto alt = save.pcMeta.find("cfg_anim_level");
            if (alt != save.pcMeta.end() && !alt->second.empty()) {
                return std::clamp(ParseIntSafe(alt->second, defaultVal), 0, 2);
            }
        } else if (key == "cfg_anim_level") {
            auto alt = save.pcMeta.find("cfg_ui_anim");
            if (alt != save.pcMeta.end() && !alt->second.empty()) {
                return std::clamp(ParseIntSafe(alt->second, defaultVal), 0, 2);
            }
        }
        return defaultVal;
    }
    const int parsed = ParseIntSafe(it->second, defaultVal);
    if (key == "cfg_ui_anim" || key == "cfg_anim_level") {
        return std::clamp(parsed, 0, 2);
    }
    return parsed;
}

void ProgressionSystem::SetConfigInt(SaveData& save, const std::string& key, int value) const {
    if (key.empty()) return;
    if (key == "cfg_ui_anim" || key == "cfg_anim_level") {
        const std::string clamped = std::to_string(std::clamp(value, 0, 2));
        save.pcMeta["cfg_ui_anim"] = clamped;
        save.pcMeta["cfg_anim_level"] = clamped;
        return;
    }
    save.pcMeta[key] = std::to_string(value);
}

float ProgressionSystem::GetConfigFloat(const SaveData& save, const std::string& key, float defaultVal) const {
    auto it = save.pcMeta.find(key);
    if (it == save.pcMeta.end() || it->second.empty()) return defaultVal;
    char* end = nullptr;
    const float v = std::strtof(it->second.c_str(), &end);
    if (end == it->second.c_str()) return defaultVal;
    return v;
}

void ProgressionSystem::SetConfigFloat(SaveData& save, const std::string& key, float value) const {
    if (key.empty()) return;
    char buf[32];
    std::snprintf(buf, sizeof(buf), "%.3f", static_cast<double>(value));
    save.pcMeta[key] = buf;
}

bool ProgressionSystem::LoadGlobalConfig(const std::string& configPath, SaveData& targetSave) const {
    if (configPath.empty()) return false;
    std::FILE* fp = std::fopen(configPath.c_str(), "rb");
    if (!fp) return false;

    std::string raw;
    char chunk[1024];
    for (;;) {
        const size_t n = std::fread(chunk, 1, sizeof(chunk), fp);
        if (n > 0) raw.append(chunk, n);
        if (n < sizeof(chunk)) {
            const bool err = (std::ferror(fp) != 0);
            std::fclose(fp);
            if (err) return false;
            break;
        }
    }
    if (raw.empty()) return false;

    auto applyKeyVal = [&](const std::string& rawKey, const std::string& valStr) {
        const std::string metaKey = MapIniSettingKeyToMetaKey(rawKey);
        if (metaKey.empty()) return;
        if (metaKey == "pc_difficulty") {
            const int diff = std::clamp(ParseIntSafe(valStr, 1), 0, 3);
            targetSave.pcMeta["pc_difficulty"] = std::to_string(diff);
        } else if (metaKey == "cfg_ui_anim" || metaKey == "cfg_anim_level") {
            const int anim = std::clamp(ParseIntSafe(valStr, 1), 0, 2);
            const std::string s = std::to_string(anim);
            targetSave.pcMeta["cfg_ui_anim"] = s;
            targetSave.pcMeta["cfg_anim_level"] = s;
        } else {
            targetSave.pcMeta[metaKey] = valStr;
        }
    };

    JsonValue root;
    if (ParseJsonLenient(raw, root) && root.IsObject()) {
        const JsonValue* settingsObj = root.Get("settings");
        const JsonValue& table = (settingsObj && settingsObj->IsObject()) ? *settingsObj : root;
        bool appliedAny = false;
        for (const auto& kv : table.objVal) {
            std::string valStr;
            if (kv.second.IsString()) {
                valStr = kv.second.strVal;
            } else if (kv.second.IsBool()) {
                valStr = kv.second.boolVal ? "1" : "0";
            } else if (kv.second.IsNumber()) {
                const double dv = kv.second.numVal;
                if (std::fabs(dv - std::round(dv)) < 1e-6) {
                    valStr = std::to_string(static_cast<long long>(std::llround(dv)));
                } else {
                    char buf[32];
                    std::snprintf(buf, sizeof(buf), "%.3f", dv);
                    valStr = buf;
                }
            } else {
                continue;
            }
            const std::string mapped = MapIniSettingKeyToMetaKey(kv.first);
            if (!mapped.empty()) {
                applyKeyVal(kv.first, valStr);
                appliedAny = true;
            }
        }
        return appliedAny || table.objVal.empty();
    }

    // Fallback: parse legacy GameMaker config.ini [settings] key=value lines.
    bool inSettings = true;
    bool parsedIni = false;
    size_t pos = 0;
    while (pos < raw.size()) {
        size_t eol = raw.find('\n', pos);
        if (eol == std::string::npos) eol = raw.size();
        std::string line = raw.substr(pos, eol - pos);
        pos = eol + 1;
        while (!line.empty() && (line.back() == '\r' || line.back() == ' ' || line.back() == '\t')) {
            line.pop_back();
        }
        size_t lead = 0;
        while (lead < line.size() && (line[lead] == ' ' || line[lead] == '\t')) ++lead;
        if (lead > 0) line.erase(0, lead);
        if (line.empty() || line[0] == ';' || line[0] == '#') continue;
        if (line.front() == '[' && line.back() == ']') {
            const std::string sec = line.substr(1, line.size() - 2);
            inSettings = (sec == "settings" || sec == "Settings");
            continue;
        }
        if (!inSettings) continue;
        const size_t eq = line.find('=');
        if (eq == std::string::npos) continue;
        std::string k = line.substr(0, eq);
        std::string v = line.substr(eq + 1);
        while (!k.empty() && (k.back() == ' ' || k.back() == '\t')) k.pop_back();
        while (!v.empty() && (v.front() == ' ' || v.front() == '\t')) v.erase(0, 1);
        if (v.size() >= 2 && v.front() == '"' && v.back() == '"') {
            v = v.substr(1, v.size() - 2);
        }
        const std::string mapped = MapIniSettingKeyToMetaKey(k);
        if (!mapped.empty()) {
            if (k == "pause_filter") {
                // Upstream pause_filter=true disables pause dim -> cfg_pause_dim=0.
                const bool disableDim = (v == "1" || v == "true" || v == "True");
                targetSave.pcMeta["cfg_pause_dim"] = disableDim ? "0" : "1";
            } else {
                applyKeyVal(k, v);
            }
            parsedIni = true;
        }
    }
    return parsedIni;
}

bool ProgressionSystem::SaveGlobalConfig(const std::string& configPath, const SaveData& sourceSave) const {
    if (configPath.empty()) return false;
    if (!EnsureParentDirs(configPath)) return false;

    std::vector<std::pair<std::string, std::string>> entries;
    auto putEntry = [&](const std::string& k, const std::string& v) {
        for (auto& kv : entries) {
            if (kv.first == k) {
                kv.second = v;
                return;
            }
        }
        entries.emplace_back(k, v);
    };

    putEntry("pc_difficulty", std::to_string(GetGameDifficulty(sourceSave)));
    putEntry("cfg_card_hp_bar", GetConfigFlag(sourceSave, "cfg_card_hp_bar", false) ? "1" : "0");
    putEntry("cfg_enemy_hp_bar", GetConfigFlag(sourceSave, "cfg_enemy_hp_bar", false) ? "1" : "0");
    putEntry("cfg_screen_shake", GetConfigFlag(sourceSave, "cfg_screen_shake", true) ? "1" : "0");
    putEntry("cfg_screen_flash", GetConfigFlag(sourceSave, "cfg_screen_flash", true) ? "1" : "0");
    putEntry("cfg_pause_dim", GetConfigFlag(sourceSave, "cfg_pause_dim", true) ? "1" : "0");
    putEntry("cfg_replace_place", GetConfigFlag(sourceSave, "cfg_replace_place", false) ? "1" : "0");
    putEntry("cfg_quick_place", GetConfigFlag(sourceSave, "cfg_quick_place", false) ? "1" : "0");
    putEntry("cfg_lose_focus_pause", GetConfigFlag(sourceSave, "cfg_lose_focus_pause", true) ? "1" : "0");
    putEntry("cfg_high_fps_interp", GetConfigFlag(sourceSave, "cfg_high_fps_interp", true) ? "1" : "0");
    putEntry("cfg_muted", GetConfigFlag(sourceSave, "cfg_muted", false) ? "1" : "0");

    const int uiAnim = GetConfigInt(sourceSave, "cfg_ui_anim", 1);
    putEntry("cfg_ui_anim", std::to_string(uiAnim));
    putEntry("cfg_anim_level", std::to_string(uiAnim));

    for (const auto& kv : sourceSave.pcMeta) {
        if (!IsGlobalConfigMetaKey(kv.first)) continue;
        if (kv.first == "pc_difficulty") {
            putEntry("pc_difficulty", std::to_string(std::clamp(ParseIntSafe(kv.second, 1), 0, 3)));
        } else if (kv.first == "cfg_ui_anim" || kv.first == "cfg_anim_level") {
            const std::string s = std::to_string(std::clamp(ParseIntSafe(kv.second, uiAnim), 0, 2));
            putEntry("cfg_ui_anim", s);
            putEntry("cfg_anim_level", s);
        } else {
            putEntry(kv.first, kv.second);
        }
    }

    std::sort(entries.begin(), entries.end(),
              [](const auto& a, const auto& b) { return a.first < b.first; });

    std::string json = "{\n  \"version\": 1,\n  \"settings\": {\n";
    for (size_t i = 0; i < entries.size(); ++i) {
        json += "    \"";
        json += EscapeJsonString(entries[i].first);
        json += "\": \"";
        json += EscapeJsonString(entries[i].second);
        json += (i + 1 < entries.size()) ? "\",\n" : "\"\n";
    }
    json += "  }\n}\n";

    const std::string tmpPath = configPath + ".tmp";
    std::FILE* fp = std::fopen(tmpPath.c_str(), "wb");
    if (!fp) return false;
    const size_t written = std::fwrite(json.data(), 1, json.size(), fp);
    const int flushRc = std::fflush(fp);
    const int closeRc = std::fclose(fp);
    if (written != json.size() || flushRc != 0 || closeRc != 0) {
        std::remove(tmpPath.c_str());
        return false;
    }
    if (std::rename(tmpPath.c_str(), configPath.c_str()) != 0) {
        std::remove(configPath.c_str());
        if (std::rename(tmpPath.c_str(), configPath.c_str()) != 0) {
            std::remove(tmpPath.c_str());
            return false;
        }
    }
    return true;
}

void ProgressionSystem::SaveCustomDeckSlot(
    SaveData& save,
    int slotIdx0to5,
    const std::vector<std::string>& deck,
    const std::string& customName
) const {
    if (slotIdx0to5 < 0 || slotIdx0to5 >= 6) return;
    CustomDeckTable table = LoadCustomDeckTable(save);
    if (!customName.empty()) {
        table.names[slotIdx0to5] = customName;
    } else if (table.names[slotIdx0to5].empty()) {
        table.names[slotIdx0to5] = "\xE5\x8D\xA1\xE7\xBB\x84" + std::to_string(slotIdx0to5 + 1);
    }
    std::vector<std::string> filtered;
    filtered.reserve(deck.size());
    for (const auto& id : deck) {
        if (!id.empty()) filtered.push_back(id);
    }
    table.decks[slotIdx0to5] = filtered;
    if (slotIdx0to5 == 0) {
        save.activeDeck = filtered;
    }
    save.pcMeta["pc_saved_decks_json"] = SerializeCustomDeckTable(table);
}

std::vector<std::string> ProgressionSystem::LoadCustomDeckSlot(const SaveData& save, int slotIdx0to5) const {
    if (slotIdx0to5 < 0 || slotIdx0to5 >= 6) return {};
    return LoadCustomDeckTable(save).decks[slotIdx0to5];
}

std::string ProgressionSystem::GetCustomDeckSlotName(const SaveData& save, int slotIdx0to5) const {
    if (slotIdx0to5 < 0 || slotIdx0to5 >= 6) return "";
    return LoadCustomDeckTable(save).names[slotIdx0to5];
}

} // namespace fvm
