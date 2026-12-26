#pragma once

#include "engine/IFileSystem.h"
#include "game/core/BattleWorld.h"
#include "game/core/DataCatalog.h"
#include "game/core/GameDataTypes.h"

#include <array>
#include <cstdint>
#include <string>
#include <unordered_map>
#include <vector>

namespace fvm {

// Stage 6A: original shovel tiers (obj_shovel_slot/Create_0.gml:13-27).
enum class ShovelLevel : int {
    Normal = 0,
    Copper = 1,
    Silver = 2,
    Gold = 3,
};
using ShovelTier = ShovelLevel;

// ============================================================================
// Meta-Game Static Definitions (loaded from rawfile/data/*.json)
// ============================================================================

struct WeaponDef {
    std::string id;
    std::string name;
    std::string description;
    std::string sprite;
    std::string icon;
    std::string obj;
    std::string slot; // "main_weapon" / "secondary_weapon" / "super_weapon"
    float atk = 0.0f;
    int cycle = 0;
    float hpIncrease = 0.0f;
    std::vector<float> atkImpact;
    std::vector<int> cycleImpact;
    int numericId = 0; // 1..18
};

struct GemDef {
    std::string id;
    std::string name;
    std::string description;
    std::string icon;
    std::string slot; // "main_weapon" / "secondary_weapon" / "super_weapon"
    std::string obj;
    int maxLevel = 15; // 10 or 15
    int firstCooldown = 0;
    float hpIncrease = 0.0f;
    int firstProduceDelay = 0;
    std::vector<float> cooldown;
    std::vector<int> range;
    std::vector<int> flameValue;
    std::vector<int> flameAmount;
    std::vector<int> starAmount;
    std::vector<float> maxTime;
    std::vector<int> value;
    std::vector<float> iceTime;
    std::vector<int> cycle;
    std::vector<float> atk;
    std::vector<float> maxHpIncrease;
    std::vector<float> atkRatio;
    int numericId = 0; // 1..18 (maps to OwnedCardSave::gemId)
};

struct AttireDef {
    std::string id;
    std::string targetCard; // "player" or card id
    std::string name;
    std::string icon;
    std::vector<std::string> sprites; // per shape 0..2 (or 1 entry for player)
    std::vector<std::string> cardSlotIcons;
    std::vector<std::vector<std::string>> outerSprites;
    std::vector<std::string> innerSprites;
    int numericId = 0; // 1..26 (maps to OwnedCardSave::attireId)

    bool IsPlayerAttire() const { return targetCard == "player"; }
};

struct CookbookModifEntry {
    std::vector<std::string> cardIds;
    std::string modifType; // "hp" / "cooldown" / "cycle" / "cost" / "atk" / "flame"
    std::string modifCalc; // "plus" / "multiply"
    float amount = 0.0f;
};

struct CookbookDef {
    std::string id;
    int rank = 0; // 0 = 上等佳肴, 1 = 秘制佳肴, 2 = 极品佳肴
    std::string title;
    std::string tinyDesc;
    std::string desc;
    int icon = 0;
    std::vector<CookbookModifEntry> modifs;
};

struct CardStatBonus {
    float hpMul = 1.0f;
    float hpAdd = 0.0f;
    float atkMul = 1.0f;
    float atkAdd = 0.0f;
    float cooldownMul = 1.0f;
    int cooldownAddFrames = 0;
    float cycleMul = 1.0f;
    int cycleAddFrames = 0;
    float costMul = 1.0f;
    int costAdd = 0;
};

struct CookbookBonuses {
    int equippedCount = 0;
    float flameMultiplier = 1.0f;
    float attackMultiplier = 1.0f;
    float hpMultiplier = 1.0f;
    float cooldownMultiplier = 1.0f;
    int flatCostDelta = 0;
    int flatCooldownDeltaFrames = 0;
    int flatCycleDeltaFrames = 0;
    bool grapeWineFastGrow = false;
    bool pineapplePuddingReflect = false;

    std::unordered_map<std::string, CardStatBonus> perCard;

    const CardStatBonus* FindCardBonus(const std::string& cardId) const;
    CardDef ApplyToCardDef(const CardDef& base) const;
};

struct ShopGoodDef {
    std::string id;
    std::string type; // "card" / "item" / "weapon" / "gem" / "card_attire" / "player_attire" / "camp"
    int cost = 0;
    std::string unlockItemId;
    std::string description;
    std::string displayName;
    std::string sprite;
    std::string coinType; // "" (gold) or "less_camp_coin" / "camp_coin"
    int targetShape = 0;  // 1 or 2 for camp evolution items

    bool IsCampShopItem() const { return type == "camp" || !coinType.empty(); }
};

struct TaskRequirementDef {
    std::string type; // "level_complete" / "card_upgrade" / "flame_left" / "cat_loss" / "card_loss" / "time_limit" / "weapon_limit" / "card_type_limit" / "slot_limit" / "card_progress_limit"
    std::string targetLevel;
    int targetCardLevel = 0;
    std::string limitCardType;
    int cardLevelLimit = 0;
    int cardShapeLimit = 0;
    int cardSkillLimit = 0;
    std::string desc;
    int require = 1;
};

struct TaskRewardDef {
    std::string type; // "gold" / "item" / "exp"
    std::string itemId;
    int amount = 0;
};

struct TaskDef {
    std::string id;
    std::string type; // "main_task" / "side_task" / "challenge_task"
    std::string title;
    std::string desc;
    bool singleGame = false;
    bool oneshot = false;
    std::string taskUnlock; // "none" or next task ID
    std::vector<TaskRequirementDef> requirements;
    std::vector<TaskRewardDef> rewards;
};

struct InfoIslandLevelEntry {
    std::string id;
    std::string name;
    std::string icon;
    std::string sprite;
    std::string description;
    int spriteIndex = 0;
};

struct MaterialDef {
    std::string id;
    std::string name;
    std::string description;
    int iconIndex = 0; // subimage index in spr_craft_material
    int gridX = 0;
    int gridY = 0;
    std::string nextTierId; // for 3-to-1 synthesis
};

struct CardCraftRule {
    int targetStar = 1; // 1..16
    std::string spicesRequire;
    int spicesAmount = 0;
    std::string cloverRequire; // "none" or "clover_1..4"
    int cloverAmount = 0;
    int goldAmount = 300;
};

struct GemCraftRule {
    int targetLevel = 1; // 1..15
    std::string crystalRequire;
    int crystalAmount = 0;
    int goldAmount = 300;
};

struct CardCraft4399Result {
    bool attempted = false;
    bool success = false;
    bool starProtected = false;
    bool starDropped = false;
    int previousStar = 0;
    int newStar = 0;
    float successRate = 0.0f;
    int goldSpent = 0;
    int insuranceFee = 0;
};

struct LevelShapeReward {
    std::string cardId;
    int targetShape = 1;
};

struct LevelDropTable {
    int gold = 0;
    int playerLevelUnlock = 0;
    int skillLevelUnlock = 0;
    std::vector<std::pair<std::string, int>> items;
    std::vector<std::string> cardUnlocks;
    std::vector<std::string> weaponUnlocks;
    std::vector<std::string> gemUnlocks;
};

struct MapNodeMeta {
    std::string mapId;
    std::string levelId;
    int playerLevelRequire = 1;
    std::vector<std::string> preLevelRequires;
    std::vector<LevelShapeReward> shapeRewards;
    bool hasParsedDropTable = false;
    LevelDropTable repeatDrops;
    LevelDropTable firstClearDrops;
};

struct LevelVictorySummary {
    bool applied = false;
    bool leveledUp = false;
    int goldGranted = 0;
    int expGranted = 0;
    int campCurrencyGranted = 0;
    int newPlayerLevel = 1;
    std::vector<std::string> unlockedCards;
    std::vector<std::string> evolvedCards;
    std::vector<std::string> unlockedWeapons;
    std::vector<std::string> unlockedGems;
    std::unordered_map<std::string, int> grantedMaterials;

    explicit operator bool() const { return applied; }
};

// ============================================================================
// ProgressionSystem — Complete Meta-Game & Progression Controller
// ============================================================================

class ProgressionSystem {
public:
    static constexpr int kMaxCardStarLevel = 16;   // Stars 0..16
    static constexpr int kMaxCardShapeIndex = 2;   // Shapes 0..2 (0转/1转/2转)
    static constexpr int kMaxCookbooksPerTier = 2; // Original UI exposes 2 equipped slots per tier
    static constexpr int kDefaultMaxDeckSlots = 5;
    static constexpr int kAbsoluteMaxDeckSlots = 21;
    static constexpr int kMaxPlayerLevel = 60;

    ProgressionSystem();

    // 1. Load all static meta-game tables from rawfile/data/*.json
    bool LoadAll(const IFileSystem& fs, const DataCatalog& catalog, std::string* errOut = nullptr);
    bool IsLoaded() const { return loaded_; }

    // Table accessors
    const std::vector<WeaponDef>& GetWeapons() const { return weapons_; }
    const std::vector<GemDef>& GetGems() const { return gems_; }
    const std::vector<AttireDef>& GetAttires() const { return attires_; }
    const std::vector<CookbookDef>& GetCookbooks() const { return cookbooks_; }
    const std::vector<ShopGoodDef>& GetShopGoods() const { return shopGoods_; }
    const std::vector<TaskDef>& GetTasks() const { return tasks_; }
    const std::vector<MaterialDef>& GetMaterials() const { return materials_; }

    const WeaponDef* FindWeapon(const std::string& id) const;
    const WeaponDef* FindWeaponByNumericId(int numericId) const;
    const GemDef* FindGem(const std::string& id) const;
    const GemDef* FindGemByNumericId(int numericId) const;
    const AttireDef* FindAttire(const std::string& id) const;
    const AttireDef* FindAttireByNumericId(int numericId) const;
    const CookbookDef* FindCookbook(const std::string& id) const;
    const ShopGoodDef* FindShopGood(const std::string& id) const;
    const TaskDef* FindTask(const std::string& id) const;
    const MaterialDef* FindMaterial(const std::string& id) const;
    const CardCraftRule* GetCardUpgradeRule(int targetStar) const;
    const GemCraftRule* GetGemUpgradeRule(int targetLevel) const;
    const MapNodeMeta* FindMapNodeMeta(const std::string& levelId) const;

    // Info Island Encyclopedia (84 cards, 69 levels, 119 enemies)
    const std::unordered_map<std::string, std::string>& GetCardEncyclopedia() const { return infoCards_; }
    const std::vector<std::string>& GetCardEncyclopediaOrder() const { return infoCardOrder_; }
    const std::unordered_map<std::string, InfoIslandLevelEntry>& GetLevelEncyclopedia() const { return infoLevels_; }
    const std::vector<std::string>& GetLevelEncyclopediaOrder() const { return infoLevelOrder_; }
    const std::unordered_map<std::string, std::string>& GetEnemyEncyclopedia() const { return infoEnemies_; }
    const std::vector<std::string>& GetEnemyEncyclopediaOrder() const { return infoEnemyOrder_; }

    std::string GetCardInfoDescription(const std::string& cardId) const;
    const InfoIslandLevelEntry* FindLevelInfo(const std::string& levelId) const;
    std::string GetEnemyInfoDescription(const std::string& enemyId) const;

    // v3.2.0: card unlock location table (63 level mappings + shop fallback) and
    // Info Island first-clear reward lines (with 3 volcanic ruins merge mappings).
    std::string GetCardUnlockLocation(const std::string& cardId) const;
    std::string GetInfoIslandRewardLevelId(const std::string& infoLevelId) const;
    std::vector<std::string> GetInfoIslandLevelRewardLines(const std::string& infoLevelId) const;

    // v3.2.0: current-star gem stat lines (gem_stat_info.gml, all 18 gems).
    std::vector<std::string> GetGemStatLines(const SaveData& save, const std::string& gemId, int level) const;

    // 2. Save Normalization & Full Sandbox Showcase Unlock
    void EnsureStarterUnlocks(SaveData& save, const DataCatalog& catalog) const;
    void UnlockAllShowcase(SaveData& save, const DataCatalog& catalog) const;
    bool IsShowcaseUnlocked(const SaveData& save, const DataCatalog& catalog) const;

    // 3. Card Ownership, Star Upgrade (0..16) & Shape Evolution (0..2)
    const OwnedCardSave* FindOwnedCard(const SaveData& save, const std::string& cardId) const;
    OwnedCardSave* FindOwnedCardMutable(SaveData& save, const std::string& cardId) const;
    bool UnlockCard(SaveData& save, const std::string& cardId, const DataCatalog& catalog,
                    int initialStar = 0, int initialMaxShape = 0) const;

    int GetMaxCardStarAllowed(const SaveData& save) const;
    int GetMaxGemLevelAllowed(const SaveData& save) const;
    int GetUpgradeCardGoldCost(int targetStar) const;
    bool CanUpgradeCardStar(const SaveData& save, const std::string& cardId,
                            const DataCatalog& catalog, bool requireMaterials = true) const;
    bool UpgradeCardStar(SaveData& save, const std::string& cardId,
                         const DataCatalog& catalog, bool requireMaterials = true) const;

    // 4399-style craft altar: clover tiers 0..4 (1.0x/1.2x/1.4x/1.8x/2.0x),
    // live success-rate preview, 6-star+ drop risk and star-protection insurance.
    static float Get4399CloverMultiplier(int cloverTier);
    float Compute4399CraftSuccessRate(int currentStar, int cloverTier) const;
    int Get4399CraftInsuranceFee(int targetStar) const;
    bool Attempt4399CardStarCraft(SaveData& save, const std::string& cardId,
                                  const DataCatalog& catalog, int cloverTier,
                                  bool useInsurance, int rngSeedOrRoll,
                                  CardCraft4399Result* outResult = nullptr) const;

    int GetCardMaxStar(const SaveData& save, const std::string& cardId) const;
    bool SetCardStar(SaveData& save, const std::string& cardId,
                     int targetStar, const DataCatalog& catalog) const;
    bool SetCardShape(SaveData& save, const std::string& cardId,
                      int targetShape, const DataCatalog& catalog) const;
    bool EvolveCardShape(SaveData& save, const std::string& cardId,
                         int targetShape, const DataCatalog& catalog) const;
    bool SetCardSkillLevel(SaveData& save, const std::string& cardId,
                           int skillLevel, const DataCatalog& catalog) const;

    // 4. Materials, Gem Synthesis (3-to-1) & Gem Star Upgrade (0..15)
    int GetMaterialCount(const SaveData& save, const std::string& materialId) const;
    void AddMaterial(SaveData& save, const std::string& materialId, int delta) const;
    bool SynthesizeMaterial(SaveData& save, const std::string& materialId) const;

    bool UnlockGem(SaveData& save, const std::string& gemId, int initialLevel = 0) const;
    bool IsGemUnlocked(const SaveData& save, const std::string& gemId) const;
    int GetGemLevel(const SaveData& save, const std::string& gemId) const;
    int GetGemMaxLevel(const SaveData& save, const std::string& gemId) const;
    bool SetGemLevel(SaveData& save, const std::string& gemId, int targetLevel) const;
    void AddGemStock(SaveData& save, const std::string& gemId, int level, int count = 1) const;
    int GetGemStock(const SaveData& save, const std::string& gemId, int level) const;

    // Synthesizes 3 lower-level gems/materials into 1 higher-level gem/material
    bool CraftGem(SaveData& save, const std::string& gemOrMaterialId) const;
    bool CraftGem(SaveData& save, const std::string& gemId, int sourceLevel) const;
    // Upgrades gem level using crystals/gold up to gem's maxLevel (10 or 15)
    bool CanUpgradeGem(const SaveData& save, const std::string& gemId, bool requireCrystals = true) const;
    bool UpgradeGem(SaveData& save, const std::string& gemId, bool requireCrystals = true) const;

    // Equip gem or attire on a card (supports both numeric ID and string ID)
    bool EquipCardGem(SaveData& save, const std::string& cardId, int gemNumericId) const;
    bool EquipCardGem(SaveData& save, const std::string& cardId, const std::string& gemId) const;
    bool EquipCardAttire(SaveData& save, const std::string& cardId, int attireNumericId) const;
    bool EquipCardAttire(SaveData& save, const std::string& cardId, const std::string& attireId) const;
    std::string GetCardEquippedAttireSprite(const SaveData& save, const std::string& cardId, int shape) const;
    std::string GetCardEquippedSlotIconSprite(const SaveData& save, const std::string& cardId, int shape) const;

    // 5. Player Weapons & Player Attires
    bool UnlockWeapon(SaveData& save, const std::string& weaponId) const;
    bool IsWeaponUnlocked(const SaveData& save, const std::string& weaponId) const;
    bool EquipWeapon(SaveData& save, const std::string& weaponId) const;
    std::string GetEquippedWeaponInSlot(const SaveData& save, const std::string& slot) const;
    bool EquipWeaponGem(SaveData& save, const std::string& slot, const std::string& gemId) const;
    std::string GetEquippedWeaponGem(const SaveData& save, const std::string& slot) const;
    bool EquipWeaponGemAtSlot(SaveData& save, const std::string& slot, int idx,
                              const std::string& gemId) const;
    std::string GetEquippedWeaponGemAtSlot(const SaveData& save, const std::string& slot, int idx) const;

    bool UnlockAttire(SaveData& save, const std::string& attireId) const;
    bool IsAttireUnlocked(const SaveData& save, const std::string& attireId) const;
    bool EquipPlayerAttire(SaveData& save, const std::string& attireId) const;
    std::string GetEquippedPlayerAttire(const SaveData& save) const;

    // 6. Cookbooks (30 recipes across 3 tiers, up to 2 fragment-unlocked slots per tier)
    int GetUnlockedCookbookSlots(const SaveData& save, int rank) const;
    bool IsCookbookEquipped(const SaveData& save, const std::string& cookbookId) const;
    bool EquipCookbook(SaveData& save, const std::string& cookbookId) const;
    bool UnequipCookbook(SaveData& save, const std::string& cookbookId) const;
    bool ToggleCookbook(SaveData& save, const std::string& cookbookId) const;
    CookbookBonuses ComputeCookbookBonuses(const SaveData& save) const;
    void ApplyBonusesToBattleWorld(BattleWorld& world, const DataCatalog& catalog, const SaveData& save) const;

    // 7. Shop & Camp Shop (77 items: gold & campCurrency / camp coins)
    int GetMaxDeckSlots(const SaveData& save) const;
    void SetMaxDeckSlots(SaveData& save, int maxSlots) const;
    bool IsShopItemSoldOut(const SaveData& save, const std::string& goodId) const;
    bool CanBuyShopItem(const SaveData& save, const std::string& goodId) const;
    bool BuyShopItem(SaveData& save, const std::string& goodId) const;

    // 8. Tasks (93 tasks: main / side / challenge)
    bool IsTaskUnlocked(const SaveData& save, const std::string& taskId) const;
    bool IsTaskClaimed(const SaveData& save, const std::string& taskId) const;
    bool IsTaskViewed(const SaveData& save, const std::string& taskId) const;
    void MarkTaskViewed(SaveData& save, const std::string& taskId) const;
    bool IsTaskCompletable(const SaveData& save, const std::string& taskId) const;
    std::vector<std::pair<int, int>> GetTaskRequirementProgress(const SaveData& save, const std::string& taskId) const;
    void RecordBattleChallengeStats(SaveData& save, const std::string& levelId,
                                    int flameLeft, int catLoss, int cardLoss,
                                    int clearTimeSec, bool usedWeaponsOrGems = false) const;
    bool EvaluateAndClaimTask(SaveData& save, const std::string& taskId) const;
    int ComputeTaskTipMode(const SaveData& save) const;
    std::array<bool, 3> ComputeTaskCategoryRedDots(const SaveData& save) const;

    // 9. Map Unlocking, Deck Slot Builder & Battle Victory Settlement
    static int ExpRequiredForNextLevel(int currentLevel);
    static bool AddPlayerExp(SaveData& save, int expDelta);

    bool IsMapUnlocked(const SaveData& save, const std::string& mapId) const;
    bool IsLevelNodeUnlocked(const SaveData& save, const std::string& mapId,
                             const std::string& levelId, const DataCatalog& catalog) const;
    std::vector<CardSlotSelection> BuildBattleDeckSlots(const SaveData& save, const DataCatalog& catalog) const;

    LevelVictorySummary ApplyLevelVictoryRewards(
        SaveData& save,
        const std::string& mapId,
        const std::string& levelId,
        bool isFirstClear
    ) const;

    // 10. Laboratory Custom / Workshop JSON Level Loader
    bool LoadCustomLevelFromJson(
        const std::string& rawJsonBytes,
        const DataCatalog& catalog,
        LevelConfig& outCfg,
        std::string* errOut = nullptr
    ) const;

    static std::string BuildSampleLaboratoryLevelJson();

    // 11. Stage 6A: original pcMeta metadata, config settings & 6 custom decks.
    // Keys match SaveManager.cpp 100%: pc_player_name, pc_player_total_time,
    // pc_item_shovel, pc_difficulty, cfg_* and pc_saved_decks_json.
    std::string GetPlayerName(const SaveData& save) const;
    void SetPlayerName(SaveData& save, const std::string& name) const;
    uint64_t GetPlayerTotalTimeFrames(const SaveData& save) const;
    void SetPlayerTotalTimeFrames(SaveData& save, uint64_t frames) const;

    ShovelLevel GetShovelLevel(const SaveData& save) const;
    std::string GetShovelLevelKey(const SaveData& save) const;
    std::string GetShovelSpriteName(const SaveData& save) const;
    float GetShovelFlameRecoveryRatio(const SaveData& save) const;
    void SetShovelLevel(SaveData& save, ShovelLevel level) const;
    void SetShovelLevelKey(SaveData& save, const std::string& levelKey) const;

    int GetGameDifficulty(const SaveData& save) const;
    void SetGameDifficulty(SaveData& save, int difficulty) const;
    std::string GetDifficultyName(int difficulty) const;

    bool IsHighFpsInterpEnabled(const SaveData& save) const;
    void SetHighFpsInterpEnabled(SaveData& save, bool enabled) const;

    bool GetConfigFlag(const SaveData& save, const std::string& key, bool defaultVal = false) const;
    void SetConfigFlag(SaveData& save, const std::string& key, bool value) const;
    int GetConfigInt(const SaveData& save, const std::string& key, int defaultVal = 0) const;
    void SetConfigInt(SaveData& save, const std::string& key, int value) const;
    float GetConfigFloat(const SaveData& save, const std::string& key, float defaultVal = 0.0f) const;
    void SetConfigFloat(SaveData& save, const std::string& key, float value) const;

    // Global config.json decoupled from per-slot save0..save4.json (preserves audio,
    // difficulty 0..3, independent card/enemy HP bars, placement toggles, and ui_anim 0..2).
    bool LoadGlobalConfig(const std::string& configPath, SaveData& targetSave) const;
    bool SaveGlobalConfig(const std::string& configPath, const SaveData& sourceSave) const;

    void SaveCustomDeckSlot(SaveData& save, int slotIdx0to5,
                            const std::vector<std::string>& deck,
                            const std::string& customName = "") const;
    std::vector<std::string> LoadCustomDeckSlot(const SaveData& save, int slotIdx0to5) const;
    std::string GetCustomDeckSlotName(const SaveData& save, int slotIdx0to5) const;

private:
    void InitStaticMaterialsAndCraftRules();
    bool LoadWeaponsAndGems(const IFileSystem& fs, std::string* errOut);
    bool LoadAttires(const IFileSystem& fs, std::string* errOut);
    bool LoadCookbooks(const IFileSystem& fs, std::string* errOut);
    bool LoadShopGoods(const IFileSystem& fs, std::string* errOut);
    bool LoadTasks(const IFileSystem& fs, std::string* errOut);
    bool LoadInfoIsland(const IFileSystem& fs, std::string* errOut);
    bool LoadMapProgressionAndLevelDrops(const IFileSystem& fs, const DataCatalog& catalog, std::string* errOut);

    bool loaded_ = false;
    std::vector<std::string> allCatalogCardIds_;

    std::vector<WeaponDef> weapons_;
    std::unordered_map<std::string, size_t> weaponIndex_;

    std::vector<GemDef> gems_;
    std::unordered_map<std::string, size_t> gemIndex_;

    std::vector<AttireDef> attires_;
    std::unordered_map<std::string, size_t> attireIndex_;

    std::vector<CookbookDef> cookbooks_;
    std::unordered_map<std::string, size_t> cookbookIndex_;

    std::vector<ShopGoodDef> shopGoods_;
    std::unordered_map<std::string, size_t> shopGoodIndex_;

    std::vector<TaskDef> tasks_;
    std::unordered_map<std::string, size_t> taskIndex_;

    std::vector<MaterialDef> materials_;
    std::unordered_map<std::string, size_t> materialIndex_;

    std::array<CardCraftRule, kMaxCardStarLevel + 1> cardCraftRules_{};
    std::array<GemCraftRule, 16> gemCraftRules_{};

    std::unordered_map<std::string, std::string> infoCards_;
    std::vector<std::string> infoCardOrder_;
    std::unordered_map<std::string, InfoIslandLevelEntry> infoLevels_;
    std::vector<std::string> infoLevelOrder_;
    std::unordered_map<std::string, std::string> infoEnemies_;
    std::vector<std::string> infoEnemyOrder_;
    std::unordered_map<std::string, std::string> cardDisplayNames_;

    std::unordered_map<std::string, MapNodeMeta> mapNodes_;
    std::unordered_map<std::string, int> cardMaxShapeByCatalog_;
};

} // namespace fvm
