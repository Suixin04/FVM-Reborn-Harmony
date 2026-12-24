#pragma once

#include "game/core/GameDataTypes.h"

#include <string>

namespace fvm {

// Hand-rolled, exception-free JSON persistence for SaveData (saveN.json v1.8)
// plus automatic detection/import of upstream FVM-Reborn PC saveN.json
// (schema v1.4..v1.9, with the load_file.gml migration chain) and lossless
// re-export as upstream v1.9 JSON.
class SaveManager {
public:
    static std::string Serialize(const SaveData& data);
    static bool Deserialize(const std::string& json, SaveData& out);

    // Structural detection of an upstream PC saveN.json payload (no
    // exception throwing; malformed JSON simply returns false).
    static bool IsUpstreamPcSaveJson(const std::string& json);

    // Emit a valid upstream FVM-Reborn v1.9 saveN.json (snake_case schema).
    static std::string SerializeUpstreamV19(const SaveData& data);

    static bool SaveToFile(const std::string& path, const SaveData& data,
                           std::string* errOut = nullptr);
    static bool LoadFromFile(const std::string& path, SaveData& out,
                             std::string* errOut = nullptr);
    static bool SaveUpstreamV19ToFile(const std::string& path, const SaveData& data,
                                      std::string* errOut = nullptr);
};

} // namespace fvm
