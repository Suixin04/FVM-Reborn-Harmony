#pragma once

#include "engine/IFileSystem.h"
#include "game/core/BattleWorld.h"
#include "game/core/GameDataTypes.h"

#include <string>
#include <unordered_map>
#include <vector>

namespace fvm {

struct MapLevelNode {
    std::string id;
    std::string name;
    std::string buttonSprite;
    int buttonIndex = 0;
    float buttonX = 0.0f;
    float buttonY = 0.0f;
    std::string levelFile;
    std::string hardLevelFile;
    std::string levelSprite;
    std::string preMusic;
    std::string eliteMusic;
    std::string bossMusic;
    int playerLevelRequire = 1;
};

struct WorldMapDef {
    std::string id;
    std::string mapName;
    std::string mapSprite;
    std::vector<MapLevelNode> levels;
};

// Loads all compiled Phase 1 JSON tables from rawfile/data/ and validates level hashes.
class DataCatalog {
public:
    bool LoadAll(const IFileSystem& fs, std::string* errOut = nullptr);

    void PopulateBattleWorld(BattleWorld& world) const;

    bool LoadLevel(
        const IFileSystem& fs,
        const std::string& levelFile,
        LevelConfig& out,
        bool verifyHash = true,
        std::string* errOut = nullptr
    ) const;

    const std::vector<CardDef>& GetCards() const { return cards_; }
    const std::vector<EnemyDef>& GetEnemies() const { return enemies_; }
    const std::vector<BossDef>& GetBosses() const { return bosses_; }
    const std::vector<WorldMapDef>& GetMaps() const { return maps_; }
    const std::unordered_map<std::string, std::string>& GetLevelHashes() const { return levelHashes_; }

    const CardDef* FindCard(const std::string& id) const;
    const EnemyDef* FindEnemy(const std::string& id) const;
    const BossDef* FindBoss(const std::string& id) const;
    const WorldMapDef* FindMap(const std::string& id) const;
    std::string FindLevelDescription(const std::string& levelId) const;

private:
    bool LoadCards(const IFileSystem& fs, std::string* errOut);
    bool LoadEnemies(const IFileSystem& fs, std::string* errOut);
    bool LoadBosses(const IFileSystem& fs, std::string* errOut);
    bool LoadMaps(const IFileSystem& fs, std::string* errOut);
    bool LoadLevelHashes(const IFileSystem& fs, std::string* errOut);
    void LoadInfoIsland(const IFileSystem& fs);

    std::vector<CardDef> cards_;
    std::unordered_map<std::string, size_t> cardIndex_;

    std::vector<EnemyDef> enemies_;
    std::unordered_map<std::string, size_t> enemyIndex_;

    std::vector<BossDef> bosses_;
    std::unordered_map<std::string, size_t> bossIndex_;

    std::vector<WorldMapDef> maps_;
    std::unordered_map<std::string, size_t> mapIndex_;

    std::unordered_map<std::string, std::string> levelHashes_;
    std::unordered_map<std::string, std::string> levelDescriptions_;
};

} // namespace fvm
