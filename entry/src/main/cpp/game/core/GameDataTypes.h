#pragma once

#include "game/core/GameEnums.h"

#include <array>
#include <cstdint>
#include <string>
#include <unordered_map>
#include <vector>

namespace fvm {

inline constexpr int kMaxCardStars = 17; // Stars 0..16 in FVM-Reborn cards_init.gml

struct CardShapeStats {
    std::string name;
    int shape = 0; // 0 = 0转, 1 = 1转, 2 = 2转
    std::string description;
    std::array<float, kMaxCardStars> hp{};
    std::array<int, kMaxCardStars> cost{};
    std::array<float, kMaxCardStars> atk{};
    std::array<float, kMaxCardStars> range{};
    std::array<int, kMaxCardStars> cooldown{}; // frames @ 60Hz
    std::array<int, kMaxCardStars> cycle{};    // frames @ 60Hz
    std::string plantType = "normal";   // "normal" | "lilypad" | "shield_outer" | "coffee"
    std::string featureType = "normal"; // "normal" | "water" | "amphi" | "dwarf" | "low" | "upgrade" | "bun" | "tbun" | "king_bun" | "king_tbun"
    std::string targetCard = "none";
};

struct CardDef {
    std::string id;
    std::vector<CardShapeStats> shapes; // 1..3 evolution forms
    std::string featureType = "normal"; // normal / water / base / overlay / nocturnal / instant
    AttackType attackType = AttackType::Shooter;
    CardLayer layer = CardLayer::Main;
    std::string cardSlotSprite;
    int plusShapeThreshold = 0;         // plus_card_init.gml (10 cards: large_fire=2, takoyaki=2, other 8=1)
    int nocturnalWakeShape = 0;         // coffee_cup/coffee_pot/oden_pot=1, rotating_coffee_pot/ice_bucket_bomb/kettle_bomb=2, water_tea_cup=99
    std::string skillField;             // "cycle" | "cooldown" | "atk" | "hp" | "flame_produce"
    std::array<float, 9> skillValues{}; // skill_init.gml levels 0..8

    float ComputeSkillRatio(int skillLevel) const {
        if (skillLevel <= 0 || skillValues[0] <= 0.0001f) return 1.0f;
        const int idx = skillLevel > 8 ? 8 : skillLevel;
        return skillValues[static_cast<size_t>(idx)] / skillValues[0];
    }

    const CardShapeStats& GetShape(int shapeIndex) const {
        if (shapes.empty()) {
            static const CardShapeStats kEmpty{};
            return kEmpty;
        }
        int idx = shapeIndex;
        if (idx < 0) idx = 0;
        if (idx >= static_cast<int>(shapes.size())) idx = static_cast<int>(shapes.size()) - 1;
        return shapes[static_cast<size_t>(idx)];
    }
};

struct EnemyDef {
    std::string id;
    std::string name;
    std::string description;
    float hp = 100.0f;
    float shield = 0.0f;
    float speed = 0.30f; // px/frame at 60Hz
    float atk = 10.0f;
    int cycle = 36;      // frames @ 60Hz
    float range = 90.0f;
    bool ashProof = false;
    std::string spriteName;
    TargetFeature feature = TargetFeature::Land;
};

struct BossDef {
    std::string id;
    std::string name;
    float hp = 9000.0f;
    std::string iconSprite;
};

struct CellInitConfig {
    TerrainType terrain = TerrainType::Normal;
    std::vector<std::string> initialPlants;
    std::vector<std::string> initialObjects;
};

struct EnemySpawnEntry {
    std::string enemyId;
    int row = -1;       // -1 = random compatible row
    int delayFrames = 0;
    float hpMultiplier = 1.0f;
    bool isBoss = false;
};

struct SubWaveConfig {
    int delayFrames = 600; // default 10s between subwaves
    std::vector<EnemySpawnEntry> spawns;
    int minWaveFrames = 240;
    int maxWaveFrames = 1500;
};

struct WaveConfig {
    int waveIndex = 1;
    bool isElite = false;
    bool isBoss = false;
    std::vector<SubWaveConfig> subwaves;
    std::string bossId;
    std::string boss2Id;
    float boss1HpModify = 1.0f;
    float boss2HpModify = 1.0f;
};

struct LevelConfig {
    std::string version = "1.1.0";
    std::string levelName;
    LevelTimeFeature timeFeature = LevelTimeFeature::Daytime;
    std::string mapSprite;
    float timeLimitSec = 0.0f;
    int mapCols = 9;
    int mapRows = 7;
    int startingFlame = 50;
    float firstWaveDelaySec = 30.0f;
    int totalWaves = 5;
    int eliteWave = 2;
    int bossWave = 5;
    std::vector<std::vector<CellInitConfig>> grid; // [row][col]
    std::vector<WaveConfig> waves;
    int minWaveFrames = 240;
    int maxWaveFrames = 1500;
    float hpRatio = 0.2f;
};

struct CardSlotSelection {
    std::string cardId;
    int shape = 0;
    int star = 0;
    int gemId = 0;
    int attireId = 0;
    int cooldownRemaining = 0;
    int maxCooldown = 0;
    int skill = 0;
};

// Compatible with FVM-Reborn saveN.json (version 1.8)
struct OwnedCardSave {
    std::string id;
    int star = 0;
    int shape = 0;
    int maxShape = 0;
    int gemId = 0;
    int attireId = 0;
    int skill = 0;
};

struct SaveData {
    double version = 1.8;
    int playerLevel = 1;
    int playerExp = 0;
    int gold = 0;
    int campCurrency = 0;
    std::string equippedWeapon;
    std::vector<OwnedCardSave> cards;
    std::vector<std::string> activeDeck;
    std::unordered_map<std::string, int> clearedLevels; // level_id -> stars/clear count
    std::unordered_map<std::string, int> materials;
    std::array<std::vector<std::string>, 3> equippedCookbook{};
    std::unordered_map<std::string, bool> settings;
    int maxSkillLevel = 0;
    bool eliteUnlocked = false;
    std::unordered_map<std::string, std::string> pcMeta;
};

} // namespace fvm
