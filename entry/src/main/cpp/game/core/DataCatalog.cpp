#include "game/core/DataCatalog.h"
#include "game/core/UpstreamCardMeta.h"
#include "engine/JsonLite.h"
#include "engine/LevelIntegrity.h"
#include "platform/OhosLog.h"

#include <algorithm>
#include <cmath>

namespace fvm {

namespace {

template <typename T>
void FillStarArray(const JsonValue* arrVal, std::array<T, kMaxCardStars>& out, T fallback) {
    out.fill(fallback);
    if (!arrVal || !arrVal->IsArray()) return;
    const size_t n = std::min(arrVal->arrVal.size(), static_cast<size_t>(kMaxCardStars));
    for (size_t i = 0; i < n; ++i) {
        out[i] = static_cast<T>(arrVal->arrVal[i].AsDouble(static_cast<double>(fallback)));
    }
    // If shorter than 17, extend last known value
    if (n > 0 && n < static_cast<size_t>(kMaxCardStars)) {
        for (size_t i = n; i < static_cast<size_t>(kMaxCardStars); ++i) {
            out[i] = out[n - 1];
        }
    }
}

TerrainType ParseTerrain(const std::string& t) {
    if (t == "water") return TerrainType::Water;
    if (t == "void" || t == "air" || t == "empty") return TerrainType::Void;
    if (t == "lava") return TerrainType::Lava;
    if (t == "ice") return TerrainType::Ice;
    if (t == "desert" || t == "sand") return TerrainType::DesertSand;
    if (t == "blocked") return TerrainType::Blocked;
    return TerrainType::Normal;
}

TargetFeature ParseTargetFeature(const std::string& f) {
    if (f == "water") return TargetFeature::Water;
    if (f == "air" || f == "fly") return TargetFeature::Air;
    if (f == "underground") return TargetFeature::Underground;
    if (f == "underwater") return TargetFeature::Underwater;
    return TargetFeature::Land;
}

void ClassifyCardMetadata(CardDef& def) {
    def.cardSlotSprite = "spr_slot_blue";
    if (def.id == "magic_chicken") {
        def.cardSlotSprite = "spr_slot_black";
    }
    // Base water carriers
    if (def.id == "wooden_plate" || def.id == "lily_pad" || def.id == "lotus_plate") {
        def.layer = CardLayer::Base;
        def.featureType = "base";
        def.attackType = AttackType::Support;
        return;
    }
    // Pure water cards
    if (def.id == "water_tea_cup" || def.id == "seagrass" || def.id == "kelp") {
        def.layer = CardLayer::Main;
        def.featureType = "water";
        def.attackType = AttackType::Shooter;
        return;
    }
    // Producers
    if (def.id == "small_fire" || def.id == "goblet_lamp" || def.id == "large_fire" ||
        def.id == "mini_pizza_oven") {
        def.attackType = AttackType::Producer;
        return;
    }
    // Walls / Defense
    if (def.id == "toast_bread" || def.id == "chocolate_bread" || def.id == "cheese_wall") {
        def.attackType = AttackType::Defense;
        return;
    }
    // Bombs / Instant traps
    if (def.id == "coke_bomb" || def.id == "ice_bucket_bomb" || def.id == "kettle_bomb" ||
        def.id == "mouse_clip" || def.id == "flour_sack" || def.id == "chili_powder" ||
        def.id == "wine_bottle_bomb") {
        def.attackType = AttackType::Bomb;
        return;
    }
    // Support
    if (def.id == "brazier" || def.id == "brazier_taurus" || def.id == "wooden_cork" ||
        def.id == "oil_lamp" || def.id == "ventilation_fan") {
        def.attackType = AttackType::Support;
        return;
    }
    def.attackType = AttackType::Shooter;
}

} // namespace

bool DataCatalog::LoadAll(const IFileSystem& fs, std::string* errOut) {
    if (!LoadCards(fs, errOut)) return false;
    if (!LoadEnemies(fs, errOut)) return false;
    if (!LoadBosses(fs, errOut)) return false;
    if (!LoadMaps(fs, errOut)) return false;
    if (!LoadLevelHashes(fs, errOut)) return false;
    LoadInfoIsland(fs);

    FVM_LOGI("DataCatalog loaded: %zu cards, %zu enemies, %zu bosses, %zu maps, %zu hashes",
             cards_.size(), enemies_.size(), bosses_.size(), maps_.size(), levelHashes_.size());
    return true;
}

bool DataCatalog::LoadCards(const IFileSystem& fs, std::string* errOut) {
    std::vector<uint8_t> raw;
    if (!fs.ReadRawFile("data/cards.json", raw)) {
        if (errOut) *errOut = "Cannot read data/cards.json";
        return false;
    }
    JsonValue root;
    if (!ParseJsonLenient(reinterpret_cast<const char*>(raw.data()), raw.size(), root, errOut)) {
        return false;
    }
    const JsonValue* arr = root.Get("cards");
    if (!arr || !arr->IsArray()) {
        if (errOut) *errOut = "cards.json missing 'cards' array";
        return false;
    }
    cards_.clear();
    cardIndex_.clear();
    cards_.reserve(arr->arrVal.size());
    for (const auto& item : arr->arrVal) {
        CardDef def{};
        def.id = item.GetString("id");
        if (def.id.empty()) continue;
        ClassifyCardMetadata(def);

        if (const JsonValue* shapes = item.Get("shapes"); shapes && shapes->IsArray()) {
            def.shapes.reserve(shapes->arrVal.size());
            for (const auto& s : shapes->arrVal) {
                CardShapeStats st{};
                st.name = s.GetString("name", def.id);
                st.shape = s.GetInt("shape", static_cast<int>(def.shapes.size()));
                st.description = s.GetString("description");
                FillStarArray<float>(s.Get("hp"), st.hp, 50.0f);
                FillStarArray<int>(s.Get("cost"), st.cost, 50);
                FillStarArray<float>(s.Get("atk"), st.atk, 0.0f);
                FillStarArray<float>(s.Get("range"), st.range, 0.0f);
                FillStarArray<int>(s.Get("cooldown"), st.cooldown, 420);
                FillStarArray<int>(s.Get("cycle"), st.cycle, 90);
                def.shapes.push_back(std::move(st));
            }
        }
        ApplyUpstreamCardMeta(def);
        cardIndex_[def.id] = cards_.size();
        cards_.push_back(std::move(def));
    }
    return !cards_.empty();
}

bool DataCatalog::LoadEnemies(const IFileSystem& fs, std::string* errOut) {
    std::vector<uint8_t> raw;
    if (!fs.ReadRawFile("data/enemies.json", raw)) {
        if (errOut) *errOut = "Cannot read data/enemies.json";
        return false;
    }
    JsonValue root;
    if (!ParseJsonLenient(reinterpret_cast<const char*>(raw.data()), raw.size(), root, errOut)) {
        return false;
    }
    const JsonValue* arr = root.Get("enemies");
    if (!arr || !arr->IsArray()) {
        if (errOut) *errOut = "enemies.json missing 'enemies' array";
        return false;
    }
    enemies_.clear();
    enemyIndex_.clear();
    enemies_.reserve(arr->arrVal.size());
    for (const auto& item : arr->arrVal) {
        EnemyDef def{};
        def.id = item.GetString("id");
        if (def.id.empty()) continue;
        def.name = item.GetString("name", def.id);
        def.description = item.GetString("description");
        def.hp = item.GetFloat("hp", 100.0f);
        def.shield = item.GetFloat("shield", 0.0f);
        def.speed = item.GetFloat("speed", 0.30f);
        def.atk = item.GetFloat("atk", 10.0f);
        def.cycle = std::max(1, item.GetInt("cycle", 36));
        def.range = item.GetFloat("range", 90.0f);
        def.ashProof = item.GetBool("ash_proof", false);
        def.spriteName = item.GetString("spr");
        def.feature = ParseTargetFeature(item.GetString("feature", "land"));
        enemyIndex_[def.id] = enemies_.size();
        enemies_.push_back(std::move(def));
    }
    return !enemies_.empty();
}

bool DataCatalog::LoadBosses(const IFileSystem& fs, std::string* errOut) {
    std::vector<uint8_t> raw;
    if (!fs.ReadRawFile("data/bosses.json", raw)) {
        if (errOut) *errOut = "Cannot read data/bosses.json";
        return false;
    }
    JsonValue root;
    if (!ParseJsonLenient(reinterpret_cast<const char*>(raw.data()), raw.size(), root, errOut)) {
        return false;
    }
    const JsonValue* arr = root.Get("bosses");
    if (!arr || !arr->IsArray()) {
        if (errOut) *errOut = "bosses.json missing 'bosses' array";
        return false;
    }
    bosses_.clear();
    bossIndex_.clear();
    bosses_.reserve(arr->arrVal.size());
    for (const auto& item : arr->arrVal) {
        BossDef def{};
        def.id = item.GetString("id");
        if (def.id.empty()) continue;
        def.name = item.GetString("name", def.id);
        def.hp = item.GetFloat("hp", 9000.0f);
        def.iconSprite = item.GetString("icon");
        bossIndex_[def.id] = bosses_.size();
        bosses_.push_back(std::move(def));
    }
    return !bosses_.empty();
}

bool DataCatalog::LoadMaps(const IFileSystem& fs, std::string* errOut) {
    std::vector<uint8_t> raw;
    if (!fs.ReadRawFile("data/maps.json", raw)) {
        if (errOut) *errOut = "Cannot read data/maps.json";
        return false;
    }
    JsonValue root;
    if (!ParseJsonLenient(reinterpret_cast<const char*>(raw.data()), raw.size(), root, errOut)) {
        return false;
    }
    const JsonValue* arr = root.Get("maps");
    if (!arr || !arr->IsArray()) {
        if (errOut) *errOut = "maps.json missing 'maps' array";
        return false;
    }
    maps_.clear();
    mapIndex_.clear();
    maps_.reserve(arr->arrVal.size());
    for (const auto& m : arr->arrVal) {
        WorldMapDef md{};
        md.id = m.GetString("id");
        md.mapName = m.GetString("map_name", md.id);
        md.mapSprite = m.GetString("map_sprite");
        if (const JsonValue* lvls = m.Get("levels_data"); lvls && lvls->IsArray()) {
            md.levels.reserve(lvls->arrVal.size());
            for (const auto& lv : lvls->arrVal) {
                MapLevelNode node{};
                node.id = lv.GetString("id");
                node.name = lv.GetString("name", node.id);
                node.buttonSprite = lv.GetString("button_spr", "spr_levelselect_button");
                node.buttonIndex = lv.GetInt("button_index", 0);
                node.buttonX = lv.GetFloat("button_x", 960.0f);
                node.buttonY = lv.GetFloat("button_y", 540.0f);
                node.levelFile = lv.GetString("level_file");
                node.hardLevelFile = lv.GetString("hard_level_file");
                node.levelSprite = lv.GetString("level_sprite");
                node.preMusic = lv.GetString("pre_music");
                node.eliteMusic = lv.GetString("elite_music");
                node.bossMusic = lv.GetString("boss_music");
                node.playerLevelRequire = lv.GetInt("player_level_require", 1);
                md.levels.push_back(std::move(node));
            }
        }
        mapIndex_[md.id] = maps_.size();
        maps_.push_back(std::move(md));
    }
    return !maps_.empty();
}

bool DataCatalog::LoadLevelHashes(const IFileSystem& fs, std::string* errOut) {
    std::vector<uint8_t> raw;
    if (!fs.ReadRawFile("data/level_hashes.json", raw)) {
        if (errOut) *errOut = "Cannot read data/level_hashes.json";
        return false;
    }
    JsonValue root;
    if (!ParseJsonLenient(reinterpret_cast<const char*>(raw.data()), raw.size(), root, errOut)) {
        return false;
    }
    const JsonValue* hashes = root.Get("hashes");
    if (!hashes || !hashes->IsObject()) {
        // Fallback if root itself is the map
        hashes = &root;
    }
    levelHashes_.clear();
    for (const auto& kv : hashes->objVal) {
        if (kv.second.IsString()) {
            levelHashes_[kv.first] = kv.second.strVal;
        }
    }
    return !levelHashes_.empty();
}

void DataCatalog::LoadInfoIsland(const IFileSystem& fs) {
    std::vector<uint8_t> raw;
    if (!fs.ReadRawFile("data/info_island.json", raw)) return;
    JsonValue root;
    if (!ParseJsonLenient(reinterpret_cast<const char*>(raw.data()), raw.size(), root)) return;
    if (const JsonValue* lvls = root.Get("levels"); lvls && lvls->IsArray()) {
        for (const auto& lv : lvls->arrVal) {
            const std::string id = lv.GetString("id");
            const std::string desc = lv.GetString("description");
            if (!id.empty() && !desc.empty()) {
                levelDescriptions_[id] = desc;
            }
        }
    }
}

void DataCatalog::PopulateBattleWorld(BattleWorld& world) const {
    for (const auto& c : cards_) world.RegisterCardDef(c);
    for (const auto& e : enemies_) world.RegisterEnemyDef(e);
    for (const auto& b : bosses_) world.RegisterBossDef(b);
}

bool DataCatalog::LoadLevel(
    const IFileSystem& fs,
    const std::string& levelFile,
    LevelConfig& out,
    bool verifyHash,
    std::string* errOut
) const {
    const std::string relKey = "level_data/" + levelFile;
    const std::string rawPath = "data/" + relKey;
    std::vector<uint8_t> raw;
    if (!fs.ReadRawFile(rawPath, raw)) {
        if (errOut) *errOut = "Cannot read level file: " + rawPath;
        return false;
    }

    if (verifyHash) {
        auto hit = levelHashes_.find(relKey);
        if (hit != levelHashes_.end()) {
            const std::string actual = LevelIntegrity::ComputeHash(raw.data(), raw.size());
            if (actual != hit->second) {
                if (errOut) *errOut = "Level hash mismatch for " + relKey;
                return false;
            }
        }
    }

    JsonValue root;
    if (!ParseJsonLenient(reinterpret_cast<const char*>(raw.data()), raw.size(), root, errOut)) {
        return false;
    }

    out = LevelConfig{};
    const JsonValue* verVal = root.Get("version");
    const bool isRealVersion = (verVal != nullptr && verVal->IsNumber());
    const double versionNum = isRealVersion ? verVal->AsDouble(1.5) : 0.0;
    if (isRealVersion) {
        char vbuf[32];
        std::snprintf(vbuf, sizeof(vbuf), "%.3g", versionNum);
        out.version = vbuf;
    } else {
        out.version = root.GetString("version", "1.1.0");
    }
    out.levelName = root.GetString("level_name", levelFile);
    const std::string tf = root.GetString("level_time_feature", "daytime");
    if (tf == "night") out.timeFeature = LevelTimeFeature::Night;
    else if (tf == "fog") out.timeFeature = LevelTimeFeature::Fog;
    else if (tf == "sandstorm") out.timeFeature = LevelTimeFeature::Sandstorm;
    else out.timeFeature = LevelTimeFeature::Daytime;

    out.mapSprite = root.GetString("map_sprite");
    out.timeLimitSec = root.GetFloat("time_limit", 0.0f);
    out.mapCols = std::clamp(root.GetInt("map_cols", 9), 1, 15);
    out.mapRows = std::clamp(root.GetInt("map_rows", 7), 1, 10);
    out.startingFlame = std::max(0, root.GetInt("starting_flame", 50));
    out.firstWaveDelaySec = std::max(1.0f, root.GetFloat("first_wave_delay", 20.0f));
    out.totalWaves = std::max(1, root.GetInt("total_waves", 5));
    out.eliteWave = root.GetInt("elite_wave", 2);
    const int explicitBossWave = root.GetInt("boss_wave", 0);
    out.bossWave = explicitBossWave;

    // Matches obj_battle/Create_0.gml:204-219: legacy string-versioned levels ("1.1.0")
    // always use default wave_max_time = 25*60 (1500), wave_min_time = 4*60 (240), hp_modify = 1.0.
    // Real-number versioned levels (1.2..1.5) read authored 60Hz frame values (falling back to 240/1500 if <=0).
    const float rawHpModify = isRealVersion ? root.GetFloat("hp_modify", 1.0f) : 1.0f;
    const float hpModify = rawHpModify > 0.01f ? rawHpModify : 1.0f;
    const float minWaveRaw = isRealVersion ? root.GetFloat("min_wave_time", 240.0f) : 240.0f;
    out.minWaveFrames = minWaveRaw > 0.0f ? static_cast<int>(std::lround(minWaveRaw)) : 240;
    const float maxWaveRaw = isRealVersion ? root.GetFloat("max_wave_time", 1500.0f) : 1500.0f;
    out.maxWaveFrames = maxWaveRaw > 0.0f ? static_cast<int>(std::lround(maxWaveRaw)) : 1500;
    const float hpRatioRaw = root.GetFloat("hp_ratio", 0.2f);
    out.hpRatio = hpRatioRaw > 0.0f ? hpRatioRaw : 0.2f;

    // Grid initialization
    out.grid.assign(static_cast<size_t>(out.mapRows),
                    std::vector<CellInitConfig>(static_cast<size_t>(out.mapCols)));
    if (const JsonValue* mapArr = root.Get("map"); mapArr && mapArr->IsArray()) {
        const size_t rCount = std::min(mapArr->arrVal.size(), static_cast<size_t>(out.mapRows));
        for (size_t r = 0; r < rCount; ++r) {
            const JsonValue& rowVal = mapArr->arrVal[r];
            if (!rowVal.IsArray()) continue;
            const size_t cCount = std::min(rowVal.arrVal.size(), static_cast<size_t>(out.mapCols));
            for (size_t c = 0; c < cCount; ++c) {
                const JsonValue& cellVal = rowVal.arrVal[c];
                CellInitConfig& cell = out.grid[r][c];
                cell.terrain = ParseTerrain(cellVal.GetString("type", "normal"));
                if (const JsonValue* pl = cellVal.Get("plant"); pl && pl->IsArray()) {
                    for (const auto& p : pl->arrVal) {
                        if (p.IsString() && !p.strVal.empty()) {
                            cell.initialPlants.push_back(p.strVal);
                        }
                    }
                }
                if (const JsonValue* ob = cellVal.Get("object"); ob && ob->IsArray()) {
                    for (const auto& o : ob->arrVal) {
                        if (o.IsString() && !o.strVal.empty()) {
                            cell.initialObjects.push_back(o.strVal);
                        }
                    }
                }
            }
        }
    }

    // Waves parsing
    if (const JsonValue* wavesArr = root.Get("waves"); wavesArr && wavesArr->IsArray()) {
        out.waves.reserve(wavesArr->arrVal.size());
        int waveSeq = 1;
        for (const auto& wVal : wavesArr->arrVal) {
            WaveConfig wc{};
            wc.waveIndex = waveSeq;
            wc.isElite = (waveSeq == out.eliteWave);
            wc.bossId = wVal.GetString("boss");
            wc.boss2Id = wVal.GetString("boss2");
            wc.isBoss = wVal.GetBool("boss_wave", false) ||
                        (explicitBossWave > 0 && waveSeq == explicitBossWave && !wc.bossId.empty());
            const float b1 = isRealVersion ? wVal.GetFloat("boss_1_hp_modify", 1.0f) : 1.0f;
            wc.boss1HpModify = b1 > 0.01f ? b1 : 1.0f;
            const float b2 = isRealVersion ? wVal.GetFloat("boss_2_hp_modify", 1.0f) : 1.0f;
            wc.boss2HpModify = b2 > 0.01f ? b2 : 1.0f;

            if (const JsonValue* swArr = wVal.Get("subwaves"); swArr && swArr->IsArray()) {
                for (size_t swi = 0; swi < swArr->arrVal.size(); ++swi) {
                    const JsonValue& swVal = swArr->arrVal[swi];
                    SubWaveConfig swc{};
                    // Upstream obj_battle/Create_0.gml:231-237: per-subwave local_max_wave_time /
                    // local_min_wave_time applies only when is_real(version) && version >= 1.3 && > 0.
                    const bool allowLocalTiming = isRealVersion && (versionNum >= 1.3 - 1e-6);
                    const float localMin = allowLocalTiming ? swVal.GetFloat("local_min_wave_time", -1.0f) : -1.0f;
                    const float localMax = allowLocalTiming ? swVal.GetFloat("local_max_wave_time", -1.0f) : -1.0f;
                    swc.minWaveFrames = (localMin > 0.0f)
                                            ? static_cast<int>(std::lround(localMin))
                                            : out.minWaveFrames;
                    swc.maxWaveFrames = (localMax > 0.0f)
                                            ? static_cast<int>(std::lround(localMax))
                                            : out.maxWaveFrames;
                    swc.delayFrames = swc.maxWaveFrames;

                    if (swi == 0 && wc.isBoss && !wc.bossId.empty()) {
                        EnemySpawnEntry bossSpawn{};
                        bossSpawn.enemyId = wc.bossId;
                        bossSpawn.row = out.mapRows / 2;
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
                            se.enemyId = eVal.GetString("type");
                            // Upstream level_data enemy_list rows are 1-based (1..map_rows),
                            // while -1 (or <=0) denotes a random lane (obj_battle/Create_0.gml:352).
                            const int rawRow = eVal.GetInt("row", -1);
                            se.row = (rawRow > 0) ? (rawRow - 1) : -1;
                            se.isBoss = (bossIndex_.count(se.enemyId) > 0);
                            // v3.2.0: level hp_modify scales non-boss wave enemies only
                            // (including wave total HP accounting in BattleWorld::StepWaveSpawner).
                            se.hpMultiplier = se.isBoss ? 1.0f : hpModify;
                            if (!se.enemyId.empty()) {
                                swc.spawns.push_back(std::move(se));
                            }
                        }
                    }
                    if (!swc.spawns.empty()) {
                        wc.subwaves.push_back(std::move(swc));
                    }
                }
            } else if (wc.isBoss && !wc.bossId.empty()) {
                SubWaveConfig swc{};
                swc.minWaveFrames = out.minWaveFrames;
                swc.maxWaveFrames = out.maxWaveFrames;
                swc.delayFrames = swc.maxWaveFrames;
                swc.spawns.push_back({wc.bossId, out.mapRows / 2, 0, wc.boss1HpModify, true});
                if (!wc.boss2Id.empty()) {
                    swc.spawns.push_back({wc.boss2Id, -1, 0, wc.boss2HpModify, true});
                }
                wc.subwaves.push_back(std::move(swc));
            }

            if (!wc.subwaves.empty()) {
                out.waves.push_back(std::move(wc));
            }
            ++waveSeq;
        }
        out.totalWaves = static_cast<int>(out.waves.size());
        if (out.bossWave <= 0) {
            for (size_t wi = 0; wi < out.waves.size(); ++wi) {
                if (out.waves[wi].isBoss) {
                    out.bossWave = static_cast<int>(wi + 1);
                    break;
                }
            }
        }
    }
    return true;
}

const CardDef* DataCatalog::FindCard(const std::string& id) const {
    auto it = cardIndex_.find(id);
    return it != cardIndex_.end() ? &cards_[it->second] : nullptr;
}

const EnemyDef* DataCatalog::FindEnemy(const std::string& id) const {
    auto it = enemyIndex_.find(id);
    return it != enemyIndex_.end() ? &enemies_[it->second] : nullptr;
}

const BossDef* DataCatalog::FindBoss(const std::string& id) const {
    auto it = bossIndex_.find(id);
    return it != bossIndex_.end() ? &bosses_[it->second] : nullptr;
}

const WorldMapDef* DataCatalog::FindMap(const std::string& id) const {
    auto it = mapIndex_.find(id);
    return it != mapIndex_.end() ? &maps_[it->second] : nullptr;
}

std::string DataCatalog::FindLevelDescription(const std::string& levelId) const {
    auto it = levelDescriptions_.find(levelId);
    return it != levelDescriptions_.end() ? it->second : "";
}

} // namespace fvm
