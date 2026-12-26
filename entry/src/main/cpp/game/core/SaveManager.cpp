#include "game/core/SaveManager.h"

#include <fcntl.h>
#include <sys/stat.h>
#include <unistd.h>

#include <algorithm>
#include <cerrno>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <vector>

// Exception-free (-fno-exceptions) JSON persistence (no exception syntax used);
// parsing is a recursive-descent scanner returning bool, numbers use strtod/strtol.

namespace fvm {

namespace {

// --- Minimal JSON DOM ------------------------------------------------------

struct JsonValue {
    enum class Type { Null, Bool, Number, String, Array, Object };
    Type type = Type::Null;
    bool boolean = false;
    double number = 0.0;
    std::string str;
    std::vector<JsonValue> arr;
    std::vector<std::pair<std::string, JsonValue>> obj;

    const JsonValue* Find(const std::string& key) const {
        for (const auto& kv : obj) {
            if (kv.first == key) {
                return &kv.second;
            }
        }
        return nullptr;
    }
};

JsonValue* FindKeyMutable(JsonValue& obj, const std::string& key) {
    for (auto& kv : obj.obj) {
        if (kv.first == key) {
            return &kv.second;
        }
    }
    return nullptr;
}

void SetKey(JsonValue& obj, const std::string& key, JsonValue value) {
    if (obj.type != JsonValue::Type::Object) {
        obj.type = JsonValue::Type::Object;
    }
    for (auto& kv : obj.obj) {
        if (kv.first == key) {
            kv.second = std::move(value);
            return;
        }
    }
    obj.obj.emplace_back(key, std::move(value));
}

JsonValue MakeNull() {
    JsonValue v;
    v.type = JsonValue::Type::Null;
    return v;
}

JsonValue MakeBool(bool b) {
    JsonValue v;
    v.type = JsonValue::Type::Bool;
    v.boolean = b;
    return v;
}

JsonValue MakeNumber(double d) {
    JsonValue v;
    v.type = JsonValue::Type::Number;
    v.number = d;
    return v;
}

JsonValue MakeString(const std::string& s) {
    JsonValue v;
    v.type = JsonValue::Type::String;
    v.str = s;
    return v;
}

JsonValue MakeArray() {
    JsonValue v;
    v.type = JsonValue::Type::Array;
    return v;
}

JsonValue MakeObject() {
    JsonValue v;
    v.type = JsonValue::Type::Object;
    return v;
}

// --- String escaping / formatting -----------------------------------------

void AppendUtf8(std::string& out, uint32_t cp) {
    if (cp <= 0x7F) {
        out.push_back(static_cast<char>(cp));
    } else if (cp <= 0x7FF) {
        out.push_back(static_cast<char>(0xC0 | (cp >> 6)));
        out.push_back(static_cast<char>(0x80 | (cp & 0x3F)));
    } else if (cp <= 0xFFFF) {
        out.push_back(static_cast<char>(0xE0 | (cp >> 12)));
        out.push_back(static_cast<char>(0x80 | ((cp >> 6) & 0x3F)));
        out.push_back(static_cast<char>(0x80 | (cp & 0x3F)));
    } else {
        out.push_back(static_cast<char>(0xF0 | (cp >> 18)));
        out.push_back(static_cast<char>(0x80 | ((cp >> 12) & 0x3F)));
        out.push_back(static_cast<char>(0x80 | ((cp >> 6) & 0x3F)));
        out.push_back(static_cast<char>(0x80 | (cp & 0x3F)));
    }
}

std::string EscapeString(const std::string& in) {
    std::string out;
    out.reserve(in.size() + 2);
    for (unsigned char c : in) {
        switch (c) {
            case '"': out += "\\\""; break;
            case '\\': out += "\\\\"; break;
            case '\n': out += "\\n"; break;
            case '\r': out += "\\r"; break;
            case '\t': out += "\\t"; break;
            case '\b': out += "\\b"; break;
            case '\f': out += "\\f"; break;
            default:
                if (c < 0x20) {
                    char buf[8];
                    std::snprintf(buf, sizeof(buf), "\\u%04x", c);
                    out += buf;
                } else {
                    out.push_back(static_cast<char>(c));
                }
        }
    }
    return out;
}

// Shortest decimal representation that round-trips to the same double.
std::string FormatDouble(double v) {
    char buf[64];
    if (std::isfinite(v) && v == std::floor(v) && std::fabs(v) < 1e15) {
        std::snprintf(buf, sizeof(buf), "%.0f", v);
        return std::string(buf);
    }
    for (int prec = 1; prec <= 17; ++prec) {
        std::snprintf(buf, sizeof(buf), "%.*g", prec, v);
        if (std::strtod(buf, nullptr) == v) {
            return std::string(buf);
        }
    }
    std::snprintf(buf, sizeof(buf), "%.17g", v);
    return std::string(buf);
}

std::string StripCR(const std::string& in) {
    std::string out;
    out.reserve(in.size());
    for (char c : in) {
        if (c != '\r') {
            out.push_back(c);
        }
    }
    return out;
}

// --- Parser ----------------------------------------------------------------

class JsonParser {
public:
    explicit JsonParser(const std::string& text) : s_(text) {}

    bool Parse(JsonValue& root) {
        if (!ParseValue(root)) {
            return false;
        }
        SkipWs();
        return i_ == s_.size(); // reject trailing garbage
    }

private:
    const std::string& s_;
    size_t i_ = 0;
    int depth_ = 0;

    void SkipWs() {
        while (i_ < s_.size()) {
            const char c = s_[i_];
            if (c == ' ' || c == '\t' || c == '\n' || c == '\r') {
                ++i_;
            } else {
                break;
            }
        }
    }

    bool ParseValue(JsonValue& v) {
        if (depth_ > 64) {
            return false;
        }
        SkipWs();
        if (i_ >= s_.size()) {
            return false;
        }
        const char c = s_[i_];
        if (c == '{') return ParseObject(v);
        if (c == '[') return ParseArray(v);
        if (c == '"') {
            v.type = JsonValue::Type::String;
            return ParseString(v.str);
        }
        if (c == 't' || c == 'f') return ParseBool(v);
        if (c == 'n') return ParseNull(v);
        if (c == '-' || (c >= '0' && c <= '9')) return ParseNumber(v);
        return false;
    }

    bool ParseObject(JsonValue& v) {
        v.type = JsonValue::Type::Object;
        ++i_; // '{'
        ++depth_;
        SkipWs();
        if (i_ < s_.size() && s_[i_] == '}') {
            ++i_;
            --depth_;
            return true;
        }
        while (true) {
            SkipWs();
            if (i_ >= s_.size() || s_[i_] != '"') {
                --depth_;
                return false;
            }
            std::string key;
            if (!ParseString(key)) {
                --depth_;
                return false;
            }
            SkipWs();
            if (i_ >= s_.size() || s_[i_] != ':') {
                --depth_;
                return false;
            }
            ++i_;
            JsonValue val;
            if (!ParseValue(val)) {
                --depth_;
                return false;
            }
            v.obj.emplace_back(std::move(key), std::move(val));
            SkipWs();
            if (i_ < s_.size() && s_[i_] == ',') {
                ++i_;
                continue;
            }
            if (i_ < s_.size() && s_[i_] == '}') {
                ++i_;
                --depth_;
                return true;
            }
            --depth_;
            return false;
        }
    }

    bool ParseArray(JsonValue& v) {
        v.type = JsonValue::Type::Array;
        ++i_; // '['
        ++depth_;
        SkipWs();
        if (i_ < s_.size() && s_[i_] == ']') {
            ++i_;
            --depth_;
            return true;
        }
        while (true) {
            JsonValue val;
            if (!ParseValue(val)) {
                --depth_;
                return false;
            }
            v.arr.push_back(std::move(val));
            SkipWs();
            if (i_ < s_.size() && s_[i_] == ',') {
                ++i_;
                continue;
            }
            if (i_ < s_.size() && s_[i_] == ']') {
                ++i_;
                --depth_;
                return true;
            }
            --depth_;
            return false;
        }
    }

    static int HexVal(char c) {
        if (c >= '0' && c <= '9') return c - '0';
        if (c >= 'a' && c <= 'f') return c - 'a' + 10;
        if (c >= 'A' && c <= 'F') return c - 'A' + 10;
        return -1;
    }

    bool ParseHex4(uint32_t& out) {
        if (i_ + 4 > s_.size()) {
            return false;
        }
        uint32_t v = 0;
        for (int k = 0; k < 4; ++k) {
            const int h = HexVal(s_[i_ + k]);
            if (h < 0) {
                return false;
            }
            v = (v << 4) | static_cast<uint32_t>(h);
        }
        i_ += 4;
        out = v;
        return true;
    }

    bool ParseString(std::string& out) {
        ++i_; // opening quote
        out.clear();
        while (i_ < s_.size()) {
            const char c = s_[i_++];
            if (c == '"') {
                return true;
            }
            if (c == '\\') {
                if (i_ >= s_.size()) {
                    return false;
                }
                const char e = s_[i_++];
                switch (e) {
                    case '"': out.push_back('"'); break;
                    case '\\': out.push_back('\\'); break;
                    case '/': out.push_back('/'); break;
                    case 'n': out.push_back('\n'); break;
                    case 'r': out.push_back('\r'); break;
                    case 't': out.push_back('\t'); break;
                    case 'b': out.push_back('\b'); break;
                    case 'f': out.push_back('\f'); break;
                    case 'u': {
                        uint32_t cp = 0;
                        if (!ParseHex4(cp)) {
                            return false;
                        }
                        if (cp >= 0xD800 && cp <= 0xDBFF) {
                            // High surrogate: expect \uXXXX low surrogate.
                            if (i_ + 2 > s_.size() || s_[i_] != '\\' || s_[i_ + 1] != 'u') {
                                return false;
                            }
                            i_ += 2;
                            uint32_t lo = 0;
                            if (!ParseHex4(lo) || lo < 0xDC00 || lo > 0xDFFF) {
                                return false;
                            }
                            cp = 0x10000 + ((cp - 0xD800) << 10) + (lo - 0xDC00);
                        } else if (cp >= 0xDC00 && cp <= 0xDFFF) {
                            return false; // lone low surrogate
                        }
                        AppendUtf8(out, cp);
                        break;
                    }
                    default: return false;
                }
            } else if (static_cast<unsigned char>(c) < 0x20) {
                return false; // raw control character not allowed
            } else {
                out.push_back(c);
            }
        }
        return false; // unterminated
    }

    bool ParseBool(JsonValue& v) {
        v.type = JsonValue::Type::Bool;
        if (s_.compare(i_, 4, "true") == 0) {
            v.boolean = true;
            i_ += 4;
            return true;
        }
        if (s_.compare(i_, 5, "false") == 0) {
            v.boolean = false;
            i_ += 5;
            return true;
        }
        return false;
    }

    bool ParseNull(JsonValue& v) {
        if (s_.compare(i_, 4, "null") == 0) {
            v.type = JsonValue::Type::Null;
            i_ += 4;
            return true;
        }
        return false;
    }

    // Validate JSON number grammar, then convert with strtod.
    bool ParseNumber(JsonValue& v) {
        const size_t start = i_;
        if (i_ < s_.size() && s_[i_] == '-') {
            ++i_;
        }
        if (i_ >= s_.size()) {
            return false;
        }
        if (s_[i_] == '0') {
            ++i_;
        } else if (s_[i_] >= '1' && s_[i_] <= '9') {
            while (i_ < s_.size() && s_[i_] >= '0' && s_[i_] <= '9') {
                ++i_;
            }
        } else {
            return false;
        }
        if (i_ < s_.size() && s_[i_] == '.') {
            ++i_;
            if (i_ >= s_.size() || s_[i_] < '0' || s_[i_] > '9') {
                return false;
            }
            while (i_ < s_.size() && s_[i_] >= '0' && s_[i_] <= '9') {
                ++i_;
            }
        }
        if (i_ < s_.size() && (s_[i_] == 'e' || s_[i_] == 'E')) {
            ++i_;
            if (i_ < s_.size() && (s_[i_] == '+' || s_[i_] == '-')) {
                ++i_;
            }
            if (i_ >= s_.size() || s_[i_] < '0' || s_[i_] > '9') {
                return false;
            }
            while (i_ < s_.size() && s_[i_] >= '0' && s_[i_] <= '9') {
                ++i_;
            }
        }
        const std::string token = s_.substr(start, i_ - start);
        char* end = nullptr;
        const double d = std::strtod(token.c_str(), &end);
        if (end == nullptr || *end != '\0') {
            return false;
        }
        v.type = JsonValue::Type::Number;
        v.number = d;
        return true;
    }
};

// --- DOM serialization -----------------------------------------------------

void AppendJson(const JsonValue& v, std::string& out) {
    switch (v.type) {
        case JsonValue::Type::Null:
            out += "null";
            break;
        case JsonValue::Type::Bool:
            out += v.boolean ? "true" : "false";
            break;
        case JsonValue::Type::Number:
            out += FormatDouble(v.number);
            break;
        case JsonValue::Type::String:
            out.push_back('"');
            out += EscapeString(v.str);
            out.push_back('"');
            break;
        case JsonValue::Type::Array:
            out.push_back('[');
            for (size_t i = 0; i < v.arr.size(); ++i) {
                if (i > 0) out.push_back(',');
                AppendJson(v.arr[i], out);
            }
            out.push_back(']');
            break;
        case JsonValue::Type::Object:
            out.push_back('{');
            for (size_t i = 0; i < v.obj.size(); ++i) {
                if (i > 0) out.push_back(',');
                out.push_back('"');
                out += EscapeString(v.obj[i].first);
                out.push_back('"');
                out.push_back(':');
                AppendJson(v.obj[i].second, out);
            }
            out.push_back('}');
            break;
    }
}

std::string SerializeJson(const JsonValue& v) {
    std::string out;
    out.reserve(128);
    AppendJson(v, out);
    return out;
}

bool ParseJsonText(const std::string& text, JsonValue& out) {
    JsonParser parser(text);
    return parser.Parse(out);
}

// --- Static upstream numericId tables (zero coupling to ProgressionSystem) -

const char* const kWeaponIds[18] = {
    "long_bao_gun",
    "star_gun",
    "ice_gun",
    "cat_gun",
    "mighty_gun",
    "steel_claw_gun",
    "bubble_gun",
    "double_water_gun",
    "ice_spoon_crossbow",
    "poseidon_dart_gun",
    "ice_mighty_gun",
    "double_ice_crossbow",
    "cookie_shield",
    "oreo_shield",
    "cut_cake_shield",
    "howitzer",
    "enhanced_howitzer",
    "rotating_water_gun",
};
static_assert(sizeof(kWeaponIds) / sizeof(kWeaponIds[0]) == 18, "18 weapons expected");

const char* const kGemIds[18] = {
    "attack_gem",
    "laser_gem",
    "bomb_gem",
    "cateye_gem",
    "freeze_gem",
    "flame_recover_gem",
    "starlight_gem",
    "holy_gem",
    "gale_gem",
    "power_gem",
    "transform_gem",
    "ice_gem",
    "health_gem",
    "produce_gem",
    "slow_down_gem",
    "bleed_gem",
    "guard_gem",
    "strength_gem",
};
static_assert(sizeof(kGemIds) / sizeof(kGemIds[0]) == 18, "18 gems expected");

struct AttireEntry {
    const char* id;
    const char* targetCard;
};

const AttireEntry kAttires[26] = {
    {"ice_egg_pisces", "ice_egg_boiler_pult"},
    {"water_pipe_libra", "double_water_pipe"},
    {"wine_rack_sagittarius", "triple_wine_rack"},
    {"brazier_taurus", "brazier"},
    {"large_fire_gemini", "large_fire"},
    {"takoyaki_cancer", "takoyaki"},
    {"gatling_popcorn", "gatlin_long_bao"},
    {"rotate_leo", "rotating_coffee_pot"},
    {"melon_virgo", "melon_shield"},
    {"bubble_maltose", "soda_bubble"},
    {"lobster_athena", "curry_lobster_cannon"},
    {"fruit_tart_pig", "fruit_tart"},
    {"player_attire_1", "player"},
    {"player_attire_2", "player"},
    {"player_attire_3", "player"},
    {"player_attire_4", "player"},
    {"player_attire_5", "player"},
    {"player_attire_6", "player"},
    {"player_attire_7", "player"},
    {"player_attire_8", "player"},
    {"player_attire_9", "player"},
    {"player_attire_10", "player"},
    {"player_attire_11", "player"},
    {"player_attire_12", "player"},
    {"player_attire_13", "player"},
    {"player_attire_14", "player"},
};
static_assert(sizeof(kAttires) / sizeof(kAttires[0]) == 26, "26 attires expected");

int WeaponNumericId(const std::string& id) {
    for (int i = 0; i < 18; ++i) {
        if (id == kWeaponIds[i]) return i + 1;
    }
    return 0;
}

const char* WeaponIdByNumeric(int numericId) {
    if (numericId < 1 || numericId > 18) return "";
    return kWeaponIds[numericId - 1];
}

int GemNumericId(const std::string& id) {
    for (int i = 0; i < 18; ++i) {
        if (id == kGemIds[i]) return i + 1;
    }
    return 0;
}

const char* GemIdByNumeric(int numericId) {
    if (numericId < 1 || numericId > 18) return "";
    return kGemIds[numericId - 1];
}

int AttireNumericId(const std::string& id) {
    for (int i = 0; i < 26; ++i) {
        if (id == kAttires[i].id) return i + 1;
    }
    return 0;
}

const AttireEntry* AttireByNumeric(int numericId) {
    if (numericId < 1 || numericId > 26) return nullptr;
    return &kAttires[numericId - 1];
}

// --- Strict-ish readers ----------------------------------------------------

bool GetIntStrict(const JsonValue& obj, const char* key, int& out) {
    const JsonValue* v = obj.Find(key);
    if (v == nullptr) {
        return true;
    }
    if (v->type != JsonValue::Type::Number) {
        return false;
    }
    out = static_cast<int>(v->number);
    return true;
}

int MapIntOr(const std::unordered_map<std::string, int>& m, const std::string& key, int def) {
    auto it = m.find(key);
    return it != m.end() ? it->second : def;
}

bool MapHas(const std::unordered_map<std::string, int>& m, const std::string& key) {
    return m.find(key) != m.end();
}

bool SettingOr(const SaveData& data, const std::string& key, bool def) {
    auto it = data.settings.find(key);
    return it != data.settings.end() ? it->second : def;
}

bool MetaInt(const SaveData& data, const char* key, int& out) {
    auto it = data.pcMeta.find(key);
    if (it == data.pcMeta.end()) {
        return false;
    }
    char* end = nullptr;
    const long v = std::strtol(it->second.c_str(), &end, 10);
    if (end == nullptr || *end != '\0' || it->second.empty()) {
        return false;
    }
    out = static_cast<int>(v);
    return true;
}

bool MetaDouble(const SaveData& data, const char* key, double& out) {
    auto it = data.pcMeta.find(key);
    if (it == data.pcMeta.end()) {
        return false;
    }
    char* end = nullptr;
    const double v = std::strtod(it->second.c_str(), &end);
    if (end == nullptr || *end != '\0' || it->second.empty()) {
        return false;
    }
    out = v;
    return true;
}

bool LoadMetaJson(const SaveData& data, const char* key, JsonValue& out) {
    auto it = data.pcMeta.find(key);
    if (it == data.pcMeta.end()) {
        return false;
    }
    return ParseJsonText(it->second, out);
}

bool JsonArrayContainsString(const JsonValue& arr, const std::string& needle) {
    if (arr.type != JsonValue::Type::Array) {
        return false;
    }
    for (const auto& e : arr.arr) {
        if (e.type == JsonValue::Type::String && e.str == needle) {
            return true;
        }
    }
    return false;
}

bool IdArrayContains(const JsonValue& arr, const std::string& id) {
    if (arr.type != JsonValue::Type::Array) {
        return false;
    }
    for (const auto& e : arr.arr) {
        if (e.type == JsonValue::Type::String && e.str == id) {
            return true;
        }
        if (e.type == JsonValue::Type::Object) {
            const JsonValue* iv = e.Find("id");
            if (iv != nullptr && iv->type == JsonValue::Type::String && iv->str == id) {
                return true;
            }
        }
    }
    return false;
}

JsonValue* EnsureFieldOfType(JsonValue& root, const char* key, JsonValue::Type type, bool& ok) {
    if (root.type != JsonValue::Type::Object) {
        ok = false;
        return nullptr;
    }
    JsonValue* existing = FindKeyMutable(root, key);
    if (existing == nullptr) {
        JsonValue nv = MakeNull();
        nv.type = type;
        root.obj.emplace_back(key, std::move(nv));
        return &root.obj.back().second;
    }
    if (existing->type != type) {
        ok = false;
        return nullptr;
    }
    return existing;
}

// --- Upstream v1.4 -> v1.9 migration chain (load_file.gml) -----------------

bool ReadUpstreamVersion(const JsonValue& root, double& ver) {
    const JsonValue* v = root.Find("version");
    if (v == nullptr) {
        ver = 1.9;
        return true;
    }
    if (v->type == JsonValue::Type::Number) {
        ver = v->number;
        return true;
    }
    if (v->type == JsonValue::Type::String) {
        if (v->str.empty()) {
            return false;
        }
        char* end = nullptr;
        const double d = std::strtod(v->str.c_str(), &end);
        if (end == nullptr || end == v->str.c_str() || *end != '\0') {
            return false;
        }
        ver = d;
        return true;
    }
    return false;
}

bool VersionEq(double a, double b) {
    return std::fabs(a - b) < 1e-6;
}

bool ApplyUpstreamMigrations(JsonValue& root, double& ver) {
    if (VersionEq(ver, 1.4)) {
        const JsonValue* completed = root.Find("completed_levels");
        const bool hasCompleted = completed != nullptr && completed->type == JsonValue::Type::Array;
        if (hasCompleted && JsonArrayContainsString(*completed, "cocoa_island_night")) {
            bool ok = true;
            JsonValue* weapons = EnsureFieldOfType(root, "unlocked_weapons", JsonValue::Type::Array, ok);
            if (!ok) return false;
            if (!IdArrayContains(*weapons, "double_water_gun")) {
                JsonValue entry = MakeObject();
                SetKey(entry, "id", MakeString("double_water_gun"));
                weapons->arr.push_back(std::move(entry));
            }
        }
        if (hasCompleted && JsonArrayContainsString(*completed, "abyss")) {
            bool ok = true;
            JsonValue* cards = EnsureFieldOfType(root, "unlocked_cards", JsonValue::Type::Array, ok);
            if (!ok) return false;
            if (!IdArrayContains(*cards, "chocolate_pult")) {
                JsonValue entry = MakeObject();
                SetKey(entry, "id", MakeString("chocolate_pult"));
                SetKey(entry, "level", MakeNumber(0));
                SetKey(entry, "shape", MakeNumber(0));
                SetKey(entry, "skill", MakeNumber(5));
                SetKey(entry, "max_level", MakeNumber(0));
                SetKey(entry, "max_shape", MakeNumber(0));
                cards->arr.push_back(std::move(entry));
            }
        }
        ver = 1.5;
    }
    if (VersionEq(ver, 1.5)) {
        if (root.type != JsonValue::Type::Object) return false;
        SetKey(root, "attires", MakeArray());
        ver = 1.6;
    }
    if (VersionEq(ver, 1.6)) {
        bool ok = true;
        JsonValue* player = EnsureFieldOfType(root, "player", JsonValue::Type::Object, ok);
        if (!ok) return false;
        SetKey(*player, "crown_version", MakeString("0.0.0"));
        ver = 1.7;
    }
    if (VersionEq(ver, 1.7)) {
        if (root.type != JsonValue::Type::Object) return false;
        JsonValue cook = MakeArray();
        for (int i = 0; i < 3; ++i) {
            cook.arr.push_back(MakeArray());
        }
        SetKey(root, "equipped_cookbook", std::move(cook));
        ver = 1.8;
    }
    if (VersionEq(ver, 1.8)) {
        const JsonValue* completed = root.Find("completed_levels");
        if (completed != nullptr && completed->type == JsonValue::Type::Array &&
            JsonArrayContainsString(*completed, "cheese_castle")) {
            bool ok = true;
            JsonValue* gems = EnsureFieldOfType(root, "unlocked_gems", JsonValue::Type::Array, ok);
            if (!ok) return false;
            if (!IdArrayContains(*gems, "holy_gem")) {
                JsonValue entry = MakeObject();
                SetKey(entry, "id", MakeString("holy_gem"));
                SetKey(entry, "level", MakeNumber(0));
                SetKey(entry, "max_level", MakeNumber(0));
                gems->arr.push_back(std::move(entry));
            }
        }
        ver = 1.9;
    }
    return true;
}

// --- Upstream PC saveN.json -> SaveData ------------------------------------

bool ImportUpstreamPcSave(const JsonValue& parsed, SaveData& out) {
    if (parsed.type != JsonValue::Type::Object) {
        return false;
    }
    double ver = 1.9;
    if (!ReadUpstreamVersion(parsed, ver)) {
        return false;
    }
    // Reject legacy v1.0..v1.3 saves outright.
    if (ver < 1.4 - 1e-6) {
        return false;
    }
    JsonValue root = parsed;
    if (!ApplyUpstreamMigrations(root, ver)) {
        return false;
    }

    SaveData d;
    d.version = ver;

    // player -> playerLevel/playerExp/gold + extra fields in pcMeta.
    if (const JsonValue* player = root.Find("player")) {
        if (player->type != JsonValue::Type::Object) {
            return false;
        }
        if (!GetIntStrict(*player, "level", d.playerLevel)) return false;
        if (!GetIntStrict(*player, "experience", d.playerExp)) return false;
        if (!GetIntStrict(*player, "gold", d.gold)) return false;
        if (const JsonValue* nm = player->Find("name")) {
            if (nm->type != JsonValue::Type::String) return false;
            d.pcMeta["pc_player_name"] = nm->str;
        }
        if (const JsonValue* tt = player->Find("total_time")) {
            if (tt->type == JsonValue::Type::Number) {
                d.pcMeta["pc_player_total_time"] = FormatDouble(tt->number);
            } else if (tt->type == JsonValue::Type::String) {
                d.pcMeta["pc_player_total_time"] = tt->str;
            } else {
                return false;
            }
        }
        if (const JsonValue* cv = player->Find("crown_version")) {
            if (cv->type != JsonValue::Type::String) return false;
            d.pcMeta["pc_player_crown_version"] = cv->str;
        }
    }

    // unlocked_cards -> cards + materials["pc_card_skill:<id>"].
    if (const JsonValue* cards = root.Find("unlocked_cards")) {
        if (cards->type != JsonValue::Type::Array) {
            return false;
        }
        for (const auto& cv : cards->arr) {
            if (cv.type != JsonValue::Type::Object) {
                return false;
            }
            const JsonValue* idv = cv.Find("id");
            if (idv == nullptr || idv->type != JsonValue::Type::String) {
                return false;
            }
            OwnedCardSave c;
            c.id = idv->str;
            if (!GetIntStrict(cv, "level", c.star)) return false;
            if (!GetIntStrict(cv, "shape", c.shape)) return false;
            if (!GetIntStrict(cv, "max_shape", c.maxShape)) return false;
            if (!GetIntStrict(cv, "skill", c.skill)) return false;
            c.maxShape = std::max(c.shape, c.maxShape);
            int maxLevel = 0;
            bool hasMaxLevel = false;
            if (const JsonValue* ml = cv.Find("max_level")) {
                if (ml->type != JsonValue::Type::Number) return false;
                maxLevel = static_cast<int>(ml->number);
                hasMaxLevel = true;
            }
            const int effMaxStar = std::max(c.star, hasMaxLevel ? maxLevel : c.star);
            d.pcMeta["pc_card_max_level:" + c.id] = std::to_string(effMaxStar);
            d.materials["unlocked_star:" + c.id] = effMaxStar;
            d.materials["unlocked_shape:" + c.id] = c.maxShape;
            d.materials["pc_card_skill:" + c.id] = c.skill;
            d.cards.push_back(std::move(c));
        }
        d.pcMeta["pc_unlocked_cards_json"] = SerializeJson(*cards);
    }

    // completed_levels -> clearedLevels.
    if (const JsonValue* completed = root.Find("completed_levels")) {
        if (completed->type != JsonValue::Type::Array) {
            return false;
        }
        for (const auto& e : completed->arr) {
            if (e.type != JsonValue::Type::String) {
                return false;
            }
            d.clearedLevels[e.str] = 1;
        }
        d.pcMeta["pc_completed_levels_order_json"] = SerializeJson(*completed);
    }

    // inventory -> materials (and sync campCurrency).
    if (const JsonValue* inventory = root.Find("inventory")) {
        if (inventory->type != JsonValue::Type::Array) {
            return false;
        }
        for (const auto& e : inventory->arr) {
            if (e.type != JsonValue::Type::Object) {
                return false;
            }
            const JsonValue* idv = e.Find("id");
            const JsonValue* amt = e.Find("amount");
            if (idv == nullptr || idv->type != JsonValue::Type::String) {
                return false;
            }
            if (amt == nullptr || amt->type != JsonValue::Type::Number) {
                return false;
            }
            d.materials[idv->str] = static_cast<int>(amt->number);
        }
        d.pcMeta["pc_inventory_order_json"] = SerializeJson(*inventory);
    }
    auto campIt = d.materials.find("camp_coin");
    if (campIt != d.materials.end()) {
        d.campCurrency = campIt->second;
    } else {
        auto lessIt = d.materials.find("less_camp_coin");
        if (lessIt != d.materials.end()) {
            d.campCurrency = lessIt->second;
        }
    }

    // unlocked_items -> max_slot/maxSkillLevel/eliteUnlocked + flags.
    if (const JsonValue* items = root.Find("unlocked_items")) {
        if (items->type != JsonValue::Type::Object) {
            return false;
        }
        if (const JsonValue* v = items->Find("max_slot")) {
            if (v->type != JsonValue::Type::Number) return false;
            d.materials["max_deck_slots"] = static_cast<int>(v->number);
        }
        if (const JsonValue* v = items->Find("max_skill_level")) {
            if (v->type != JsonValue::Type::Number) return false;
            d.maxSkillLevel = static_cast<int>(v->number);
        }
        if (const JsonValue* v = items->Find("elite_unlocked")) {
            if (v->type != JsonValue::Type::Bool) return false;
            d.eliteUnlocked = v->boolean;
        }
        if (const JsonValue* v = items->Find("max_card_level")) {
            if (v->type != JsonValue::Type::Number) return false;
            d.pcMeta["pc_item_max_card_level"] = std::to_string(static_cast<int>(v->number));
        }
        if (const JsonValue* v = items->Find("max_gem_level")) {
            if (v->type != JsonValue::Type::Number) return false;
            d.pcMeta["pc_item_max_gem_level"] = std::to_string(static_cast<int>(v->number));
        }
        if (const JsonValue* v = items->Find("shovel")) {
            if (v->type != JsonValue::Type::String) return false;
            d.pcMeta["pc_item_shovel"] = v->str;
        }
        if (const JsonValue* v = items->Find("mario_mouse_killed")) {
            if (v->type != JsonValue::Type::Bool) return false;
            d.settings["pc_mario_mouse_killed"] = v->boolean;
        }
        if (const JsonValue* v = items->Find("arno_killed")) {
            if (v->type != JsonValue::Type::Bool) return false;
            d.settings["pc_arno_killed"] = v->boolean;
        }
        if (const JsonValue* v = items->Find("max_shape")) {
            if (v->type != JsonValue::Type::Array) return false;
        }
        d.pcMeta["pc_unlocked_items_json"] = SerializeJson(*items);
    }

    // unlocked_weapons -> settings["weapon:<id>"].
    if (const JsonValue* weapons = root.Find("unlocked_weapons")) {
        if (weapons->type != JsonValue::Type::Array) {
            return false;
        }
        for (const auto& e : weapons->arr) {
            std::string id;
            if (e.type == JsonValue::Type::String) {
                id = e.str;
            } else if (e.type == JsonValue::Type::Object) {
                const JsonValue* idv = e.Find("id");
                if (idv == nullptr || idv->type != JsonValue::Type::String) {
                    return false;
                }
                id = idv->str;
            } else {
                return false;
            }
            if (!id.empty()) {
                d.settings["weapon:" + id] = true;
            }
        }
        d.pcMeta["pc_unlocked_weapons_json"] = SerializeJson(*weapons);
    }

    // unlocked_gems -> settings["gem:<id>"] + materials["gem_lv:<id>"].
    if (const JsonValue* gems = root.Find("unlocked_gems")) {
        if (gems->type != JsonValue::Type::Array) {
            return false;
        }
        for (const auto& e : gems->arr) {
            if (e.type != JsonValue::Type::Object) {
                return false;
            }
            const JsonValue* idv = e.Find("id");
            if (idv == nullptr || idv->type != JsonValue::Type::String) {
                return false;
            }
            int level = 0;
            int maxLevel = 0;
            if (!GetIntStrict(e, "level", level)) return false;
            if (!GetIntStrict(e, "max_level", maxLevel)) return false;
            const int effMaxLevel = std::max(level, maxLevel);
            d.settings["gem:" + idv->str] = true;
            d.materials["gem_lv:" + idv->str] = level;
            d.materials["gem_max_lv:" + idv->str] = effMaxLevel;
        }
        d.pcMeta["pc_unlocked_gems_json"] = SerializeJson(*gems);
    }

    // equipped_items -> equippedWeapon/equip_slot/equip_gem_n/equip_gem.
    if (const JsonValue* equipped = root.Find("equipped_items")) {
        if (equipped->type != JsonValue::Type::Object) {
            return false;
        }
        static const char* const kSlots[3] = {"main_weapon", "secondary_weapon", "super_weapon"};
        for (int s = 0; s < 3; ++s) {
            const std::string slot = kSlots[s];
            std::string weaponId;
            std::vector<std::string> gems;
            if (const JsonValue* slotv = equipped->Find(slot)) {
                if (slotv->type != JsonValue::Type::Object) {
                    return false;
                }
                if (const JsonValue* idv = slotv->Find("id")) {
                    if (idv->type != JsonValue::Type::String) return false;
                    weaponId = idv->str;
                }
                if (const JsonValue* gv = slotv->Find("gems")) {
                    if (gv->type != JsonValue::Type::Array) return false;
                    for (const auto& ge : gv->arr) {
                        if (ge.type != JsonValue::Type::String) return false;
                        gems.push_back(ge.str);
                    }
                }
            }
            const int weaponNumId = WeaponNumericId(weaponId);
            d.materials["equip_slot:" + slot] = weaponNumId;
            if (slot == "main_weapon") {
                d.equippedWeapon = weaponId;
            }
            int firstGem = 0;
            for (int i = 0; i < 3; ++i) {
                int gemNumId = 0;
                if (i < static_cast<int>(gems.size())) {
                    gemNumId = GemNumericId(gems[static_cast<size_t>(i)]);
                }
                d.materials["equip_gem_n:" + slot + ":" + std::to_string(i)] = gemNumId;
                if (firstGem == 0 && gemNumId > 0) {
                    firstGem = gemNumId;
                }
            }
            d.materials["equip_gem:" + slot] = firstGem;
        }
    }

    // saved_decks -> activeDeck (first deck) + full raw copy in pcMeta.
    if (const JsonValue* decks = root.Find("saved_decks")) {
        if (decks->type != JsonValue::Type::Array) {
            return false;
        }
        for (const auto& e : decks->arr) {
            if (e.type != JsonValue::Type::Object) {
                return false;
            }
            if (const JsonValue* nm = e.Find("name")) {
                if (nm->type != JsonValue::Type::String) return false;
            }
            if (const JsonValue* cid = e.Find("card_id")) {
                if (cid->type != JsonValue::Type::Array) return false;
                for (const auto& ce : cid->arr) {
                    if (ce.type != JsonValue::Type::String) return false;
                }
            }
        }
        if (!decks->arr.empty()) {
            const JsonValue& first = decks->arr[0];
            if (const JsonValue* cid = first.Find("card_id")) {
                for (const auto& ce : cid->arr) {
                    if (!ce.str.empty()) {
                        d.activeDeck.push_back(ce.str);
                    }
                }
            }
        }
        d.pcMeta["pc_saved_decks_json"] = SerializeJson(*decks);
    }

    // equipped_cookbook -> equippedCookbook.
    if (const JsonValue* cookbook = root.Find("equipped_cookbook")) {
        if (cookbook->type != JsonValue::Type::Array || cookbook->arr.size() != 3) {
            return false;
        }
        for (int slot = 0; slot < 3; ++slot) {
            const JsonValue& sv = cookbook->arr[slot];
            if (sv.type != JsonValue::Type::Array) {
                return false;
            }
            for (const auto& item : sv.arr) {
                if (item.type != JsonValue::Type::String) {
                    return false;
                }
                d.equippedCookbook[slot].push_back(item.str);
            }
        }
    }

    // tasks / completed_tasks -> settings + raw copies in pcMeta.
    if (const JsonValue* tasks = root.Find("tasks")) {
        if (tasks->type != JsonValue::Type::Array) {
            return false;
        }
        for (const auto& e : tasks->arr) {
            if (e.type != JsonValue::Type::Object) {
                return false;
            }
            const JsonValue* idv = e.Find("id");
            if (idv == nullptr || idv->type != JsonValue::Type::String) {
                return false;
            }
            std::string taskState;
            if (const JsonValue* st = e.Find("state")) {
                if (st->type != JsonValue::Type::String) return false;
                taskState = st->str;
            }
            if (const JsonValue* pr = e.Find("progress")) {
                if (pr->type != JsonValue::Type::Array) return false;
                for (const auto& pv : pr->arr) {
                    if (pv.type != JsonValue::Type::Number) return false;
                }
            }
            d.settings["task_unlocked:" + idv->str] = true;
            if (taskState == "claimed") {
                d.settings["task_claimed:" + idv->str] = true;
                d.settings["task_viewed:" + idv->str] = true;
            } else if (taskState == "completed") {
                d.settings["task_completed:" + idv->str] = true;
                d.settings["task_viewed:" + idv->str] = true;
            } else if (taskState == "in_progress") {
                d.settings["task_viewed:" + idv->str] = true;
            }
        }
        d.pcMeta["pc_tasks_json"] = SerializeJson(*tasks);
    }
    if (const JsonValue* ctasks = root.Find("completed_tasks")) {
        if (ctasks->type != JsonValue::Type::Array) {
            return false;
        }
        for (const auto& e : ctasks->arr) {
            if (e.type != JsonValue::Type::String) {
                return false;
            }
            d.settings["task_unlocked:" + e.str] = true;
            d.settings["task_claimed:" + e.str] = true;
        }
        d.pcMeta["pc_completed_tasks_json"] = SerializeJson(*ctasks);
    }

    // attires -> settings["attire:<id>"] + equip_player_attire / card attireId.
    if (const JsonValue* attires = root.Find("attires")) {
        if (attires->type != JsonValue::Type::Array) {
            return false;
        }
        int equippedPlayerAttireId = 0;
        for (const auto& e : attires->arr) {
            if (e.type != JsonValue::Type::Object) {
                return false;
            }
            const JsonValue* aidv = e.Find("attire_id");
            if (aidv == nullptr || aidv->type != JsonValue::Type::String) {
                return false;
            }
            std::string state = "unequipped";
            if (const JsonValue* st = e.Find("state")) {
                if (st->type != JsonValue::Type::String) return false;
                state = st->str;
            }
            const std::string& attireId = aidv->str;
            d.settings["attire:" + attireId] = true;
            const int numericId = AttireNumericId(attireId);
            const AttireEntry* ref = AttireByNumeric(numericId);
            if (ref != nullptr) {
                const bool isEquipped = state == "equipped";
                if (ref->targetCard == std::string("player")) {
                    if (isEquipped) {
                        equippedPlayerAttireId = numericId;
                    }
                } else if (isEquipped) {
                    for (auto& oc : d.cards) {
                        if (oc.id == ref->targetCard) {
                            oc.attireId = numericId;
                        }
                    }
                }
            }
        }
        if (equippedPlayerAttireId > 0) {
            d.materials["equip_player_attire"] = equippedPlayerAttireId;
        }
        d.pcMeta["pc_attires_json"] = SerializeJson(*attires);
    }

    out = std::move(d);
    return true;
}

// --- DOM -> SaveData (C++ camelCase schema) --------------------------------

bool ReadInt(const JsonValue* v, int& out) {
    if (v == nullptr) {
        return true; // missing -> keep default
    }
    if (v->type != JsonValue::Type::Number) {
        return false;
    }
    out = static_cast<int>(v->number);
    return true;
}

bool ReadBool(const JsonValue* v, bool& out) {
    if (v == nullptr) {
        return true;
    }
    if (v->type != JsonValue::Type::Bool) {
        return false;
    }
    out = v->boolean;
    return true;
}

bool ReadString(const JsonValue* v, std::string& out) {
    if (v == nullptr) {
        return true;
    }
    if (v->type != JsonValue::Type::String) {
        return false;
    }
    out = v->str;
    return true;
}

bool ToSaveData(const JsonValue& root, SaveData& out) {
    if (root.type != JsonValue::Type::Object) {
        return false;
    }
    out = SaveData{};

    if (const JsonValue* v = root.Find("version")) {
        if (v->type != JsonValue::Type::Number) {
            return false;
        }
        out.version = v->number;
    }
    if (!ReadInt(root.Find("playerLevel"), out.playerLevel)) return false;
    if (!ReadInt(root.Find("playerExp"), out.playerExp)) return false;
    if (!ReadInt(root.Find("gold"), out.gold)) return false;
    if (!ReadInt(root.Find("campCurrency"), out.campCurrency)) return false;
    if (!ReadString(root.Find("equippedWeapon"), out.equippedWeapon)) return false;

    if (const JsonValue* cards = root.Find("cards")) {
        if (cards->type != JsonValue::Type::Array) {
            return false;
        }
        for (const auto& cv : cards->arr) {
            if (cv.type != JsonValue::Type::Object) {
                return false;
            }
            OwnedCardSave c;
            if (!ReadString(cv.Find("id"), c.id)) return false;
            if (!ReadInt(cv.Find("star"), c.star)) return false;
            if (!ReadInt(cv.Find("shape"), c.shape)) return false;
            if (!ReadInt(cv.Find("maxShape"), c.maxShape)) return false;
            if (!ReadInt(cv.Find("gemId"), c.gemId)) return false;
            if (!ReadInt(cv.Find("attireId"), c.attireId)) return false;
            if (!ReadInt(cv.Find("skill"), c.skill)) return false;
            out.cards.push_back(std::move(c));
        }
    }

    if (const JsonValue* deck = root.Find("activeDeck")) {
        if (deck->type != JsonValue::Type::Array) {
            return false;
        }
        for (const auto& dv : deck->arr) {
            if (dv.type != JsonValue::Type::String) {
                return false;
            }
            out.activeDeck.push_back(dv.str);
        }
    }

    auto readIntMap = [&](const char* key, std::unordered_map<std::string, int>& dst) -> bool {
        const JsonValue* m = root.Find(key);
        if (m == nullptr) {
            return true;
        }
        if (m->type != JsonValue::Type::Object) {
            return false;
        }
        for (const auto& kv : m->obj) {
            if (kv.second.type != JsonValue::Type::Number) {
                return false;
            }
            dst[kv.first] = static_cast<int>(kv.second.number);
        }
        return true;
    };
    if (!readIntMap("clearedLevels", out.clearedLevels)) return false;
    if (!readIntMap("materials", out.materials)) return false;

    if (const JsonValue* cook = root.Find("equippedCookbook")) {
        if (cook->type != JsonValue::Type::Array || cook->arr.size() != 3) {
            return false;
        }
        for (int slot = 0; slot < 3; ++slot) {
            const JsonValue& sv = cook->arr[slot];
            if (sv.type != JsonValue::Type::Array) {
                return false;
            }
            for (const auto& item : sv.arr) {
                if (item.type != JsonValue::Type::String) {
                    return false;
                }
                out.equippedCookbook[slot].push_back(item.str);
            }
        }
    }

    if (const JsonValue* settings = root.Find("settings")) {
        if (settings->type != JsonValue::Type::Object) {
            return false;
        }
        for (const auto& kv : settings->obj) {
            if (kv.second.type != JsonValue::Type::Bool) {
                return false;
            }
            out.settings[kv.first] = kv.second.boolean;
        }
    }

    if (!ReadInt(root.Find("maxSkillLevel"), out.maxSkillLevel)) return false;
    if (!ReadBool(root.Find("eliteUnlocked"), out.eliteUnlocked)) return false;

    if (const JsonValue* meta = root.Find("pcMeta")) {
        if (meta->type != JsonValue::Type::Object) {
            return false;
        }
        for (const auto& kv : meta->obj) {
            if (kv.second.type != JsonValue::Type::String) {
                return false;
            }
            out.pcMeta[kv.first] = kv.second.str;
        }
    }

    return true;
}

// --- POSIX file helpers ----------------------------------------------------

void SetErr(std::string* errOut, const std::string& msg) {
    if (errOut != nullptr) {
        *errOut = msg;
    }
}

bool WriteAll(int fd, const char* data, size_t size) {
    size_t done = 0;
    while (done < size) {
        const ssize_t n = ::write(fd, data + done, size - done);
        if (n < 0) {
            if (errno == EINTR) {
                continue;
            }
            return false;
        }
        if (n == 0) {
            return false;
        }
        done += static_cast<size_t>(n);
    }
    return true;
}

bool ReadWholeFile(const std::string& path, std::string& out) {
    const int fd = ::open(path.c_str(), O_RDONLY | O_CLOEXEC);
    if (fd < 0) {
        return false;
    }
    struct stat st {};
    if (::fstat(fd, &st) != 0 || st.st_size < 0) {
        ::close(fd);
        return false;
    }
    out.clear();
    out.resize(static_cast<size_t>(st.st_size));
    size_t done = 0;
    while (done < out.size()) {
        const ssize_t n = ::read(fd, &out[done], out.size() - done);
        if (n < 0) {
            if (errno == EINTR) {
                continue;
            }
            ::close(fd);
            return false;
        }
        if (n == 0) {
            break;
        }
        done += static_cast<size_t>(n);
    }
    ::close(fd);
    out.resize(done);
    return true;
}

// Atomic write: .tmp -> fsync -> read-back verify -> rename -> final read-back.
bool WriteJsonAtomically(const std::string& path, const std::string& json, std::string* errOut) {
    SetErr(errOut, "");
    const std::string tmp = path + ".tmp";

    const int fd = ::open(tmp.c_str(), O_WRONLY | O_CREAT | O_TRUNC | O_CLOEXEC, 0644);
    if (fd < 0) {
        SetErr(errOut, "cannot create save file: " + tmp);
        return false;
    }
    const bool wrote = WriteAll(fd, json.data(), json.size());
    if (wrote) {
        ::fsync(fd);
    }
    ::close(fd);
    if (!wrote) {
        ::unlink(tmp.c_str());
        SetErr(errOut, "failed writing save file: " + tmp);
        return false;
    }

    // Read back the temp file and verify before committing (save_file.gml).
    std::string readTmp;
    if (!ReadWholeFile(tmp, readTmp)) {
        ::unlink(tmp.c_str());
        SetErr(errOut, "cannot read back temp save: " + tmp);
        return false;
    }
    if (StripCR(readTmp) != StripCR(json)) {
        ::unlink(tmp.c_str());
        SetErr(errOut, "read-back mismatch on temp save: " + tmp);
        return false;
    }

    if (::rename(tmp.c_str(), path.c_str()) != 0) {
        ::unlink(tmp.c_str());
        SetErr(errOut, "cannot rename save into place: " + path);
        return false;
    }

    // Final read-back verification of the committed file.
    std::string readFinal;
    if (!ReadWholeFile(path, readFinal)) {
        SetErr(errOut, "cannot read back saved file: " + path);
        return false;
    }
    if (StripCR(readFinal) != StripCR(json)) {
        SetErr(errOut, "read-back mismatch on saved file: " + path);
        return false;
    }
    return true;
}

bool IsSyntheticMaterialKey(const std::string& key) {
    if (key == "max_deck_slots" || key == "equip_player_attire" ||
        key == "max_card_level" || key == "max_gem_level") {
        return true;
    }
    static const char* const kPrefixes[] = {
        "pc_card_skill:",
        "equip_slot:",
        "equip_gem:",
        "equip_gem_n:",
        "gem_lv:",
        "gem_max_lv:",
        "gem_stock:",
        "unlocked_shape:",
        "unlocked_star:",
        "weapon:",
        "attire:",
        "stats_recorded:",
        "best_flame:",
        "min_cat_loss:",
        "min_card_loss:",
        "min_clear_time:",
    };
    for (const char* prefix : kPrefixes) {
        const size_t n = std::strlen(prefix);
        if (key.size() >= n && key.compare(0, n, prefix) == 0) {
            return true;
        }
    }
    return false;
}

bool IsWeaponEquippedInSave(const SaveData& data, const std::string& weaponId) {
    static const char* const kSlots[3] = {"main_weapon", "secondary_weapon", "super_weapon"};
    for (int s = 0; s < 3; ++s) {
        const int nid = MapIntOr(data.materials, std::string("equip_slot:") + kSlots[s], 0);
        if (nid > 0) {
            const char* id = WeaponIdByNumeric(nid);
            if (id != nullptr && weaponId == id) {
                return true;
            }
        }
    }
    return false;
}

bool IsWeaponUnlockedInSave(const SaveData& data, const std::string& weaponId) {
    if (SettingOr(data, "weapon:" + weaponId, false)) return true;
    if (MapIntOr(data.materials, "weapon:" + weaponId, 0) > 0) return true;
    if (data.equippedWeapon == weaponId) return true;
    return IsWeaponEquippedInSave(data, weaponId);
}

bool IsGemUnlockedInSave(const SaveData& data, const std::string& gemId) {
    if (SettingOr(data, "gem:" + gemId, false)) return true;
    return MapHas(data.materials, "gem_lv:" + gemId);
}

bool IsAttireUnlockedInSave(const SaveData& data, const std::string& attireId) {
    if (SettingOr(data, "attire:" + attireId, false)) return true;
    return MapIntOr(data.materials, "attire:" + attireId, 0) > 0;
}

} // namespace

// --- Public API ------------------------------------------------------------

std::string SaveManager::Serialize(const SaveData& data) {
    std::string j;
    j.reserve(512);
    j += "{";
    j += "\"version\":" + FormatDouble(data.version);
    j += ",\"playerLevel\":" + std::to_string(data.playerLevel);
    j += ",\"playerExp\":" + std::to_string(data.playerExp);
    j += ",\"gold\":" + std::to_string(data.gold);
    j += ",\"campCurrency\":" + std::to_string(data.campCurrency);
    j += ",\"equippedWeapon\":\"" + EscapeString(data.equippedWeapon) + "\"";

    j += ",\"cards\":[";
    for (size_t i = 0; i < data.cards.size(); ++i) {
        const OwnedCardSave& c = data.cards[i];
        if (i > 0) {
            j += ",";
        }
        j += "{\"id\":\"" + EscapeString(c.id) + "\"";
        j += ",\"star\":" + std::to_string(c.star);
        j += ",\"shape\":" + std::to_string(c.shape);
        j += ",\"maxShape\":" + std::to_string(c.maxShape);
        j += ",\"gemId\":" + std::to_string(c.gemId);
        j += ",\"attireId\":" + std::to_string(c.attireId);
        j += ",\"skill\":" + std::to_string(c.skill);
        j += "}";
    }
    j += "]";

    j += ",\"activeDeck\":[";
    for (size_t i = 0; i < data.activeDeck.size(); ++i) {
        if (i > 0) {
            j += ",";
        }
        j += "\"" + EscapeString(data.activeDeck[i]) + "\"";
    }
    j += "]";

    auto writeIntMap = [&](const char* key, const std::unordered_map<std::string, int>& m) {
        j += ",\"";
        j += key;
        j += "\":{";
        std::vector<std::string> keys;
        keys.reserve(m.size());
        for (const auto& kv : m) {
            keys.push_back(kv.first);
        }
        std::sort(keys.begin(), keys.end());
        bool first = true;
        for (const auto& k : keys) {
            if (!first) {
                j += ",";
            }
            first = false;
            j += "\"" + EscapeString(k) + "\":" + std::to_string(m.find(k)->second);
        }
        j += "}";
    };
    writeIntMap("clearedLevels", data.clearedLevels);
    writeIntMap("materials", data.materials);

    j += ",\"equippedCookbook\":[";
    for (int slot = 0; slot < 3; ++slot) {
        if (slot > 0) {
            j += ",";
        }
        j += "[";
        const auto& items = data.equippedCookbook[slot];
        for (size_t i = 0; i < items.size(); ++i) {
            if (i > 0) {
                j += ",";
            }
            j += "\"" + EscapeString(items[i]) + "\"";
        }
        j += "]";
    }
    j += "]";

    j += ",\"settings\":{";
    {
        std::vector<std::string> keys;
        keys.reserve(data.settings.size());
        for (const auto& kv : data.settings) {
            keys.push_back(kv.first);
        }
        std::sort(keys.begin(), keys.end());
        bool first = true;
        for (const auto& k : keys) {
            if (!first) {
                j += ",";
            }
            first = false;
            j += "\"" + EscapeString(k) + "\":" + (data.settings.at(k) ? "true" : "false");
        }
    }
    j += "}";

    j += ",\"maxSkillLevel\":" + std::to_string(data.maxSkillLevel);
    j += ",\"eliteUnlocked\":";
    j += data.eliteUnlocked ? "true" : "false";

    j += ",\"pcMeta\":{";
    {
        std::vector<std::string> keys;
        keys.reserve(data.pcMeta.size());
        for (const auto& kv : data.pcMeta) {
            keys.push_back(kv.first);
        }
        std::sort(keys.begin(), keys.end());
        bool first = true;
        for (const auto& k : keys) {
            if (!first) {
                j += ",";
            }
            first = false;
            j += "\"" + EscapeString(k) + "\":\"" + EscapeString(data.pcMeta.at(k)) + "\"";
        }
    }
    j += "}";

    j += "}";
    return j;
}

bool SaveManager::Deserialize(const std::string& json, SaveData& out) {
    JsonValue root;
    JsonParser parser(json);
    if (!parser.Parse(root)) {
        return false;
    }
    if (root.type == JsonValue::Type::Object && root.Find("playerLevel") == nullptr) {
        const JsonValue* player = root.Find("player");
        const JsonValue* cards = root.Find("unlocked_cards");
        const bool hasPlayerObject = player != nullptr && player->type == JsonValue::Type::Object;
        const bool hasCardsArray = cards != nullptr && cards->type == JsonValue::Type::Array;
        if (hasPlayerObject || hasCardsArray) {
            return ImportUpstreamPcSave(root, out);
        }
    }
    return ToSaveData(root, out);
}

bool SaveManager::IsUpstreamPcSaveJson(const std::string& json) {
    JsonValue root;
    JsonParser parser(json);
    if (!parser.Parse(root)) {
        return false;
    }
    if (root.type != JsonValue::Type::Object) {
        return false;
    }
    if (root.Find("playerLevel") != nullptr) {
        return false;
    }
    const JsonValue* player = root.Find("player");
    if (player != nullptr && player->type == JsonValue::Type::Object) {
        return true;
    }
    const JsonValue* cards = root.Find("unlocked_cards");
    if (cards != nullptr && cards->type == JsonValue::Type::Array) {
        return true;
    }
    return false;
}

std::string SaveManager::SerializeUpstreamV19(const SaveData& data) {
    JsonValue root = MakeObject();
    SetKey(root, "version", MakeNumber(1.9));

    // player
    JsonValue player = MakeObject();
    SetKey(player, "gold", MakeNumber(static_cast<double>(data.gold)));
    SetKey(player, "level", MakeNumber(static_cast<double>(data.playerLevel)));
    SetKey(player, "experience", MakeNumber(static_cast<double>(data.playerExp)));
    std::string playerName = "Player";
    if (auto it = data.pcMeta.find("pc_player_name"); it != data.pcMeta.end()) {
        playerName = it->second;
    }
    SetKey(player, "name", MakeString(playerName));
    double totalTime = 0.0;
    MetaDouble(data, "pc_player_total_time", totalTime);
    SetKey(player, "total_time", MakeNumber(totalTime));
    std::string crownVersion = "0.0.0";
    if (auto it = data.pcMeta.find("pc_player_crown_version"); it != data.pcMeta.end()) {
        crownVersion = it->second;
    }
    SetKey(player, "crown_version", MakeString(crownVersion));
    SetKey(root, "player", std::move(player));

    // unlocked_cards
    JsonValue rawCards;
    const bool hasRawCards =
        LoadMetaJson(data, "pc_unlocked_cards_json", rawCards) &&
        rawCards.type == JsonValue::Type::Array;
    JsonValue cardsArr = MakeArray();
    for (const auto& c : data.cards) {
        JsonValue entry = MakeObject();
        bool fromRaw = false;
        if (hasRawCards) {
            for (const auto& raw : rawCards.arr) {
                if (raw.type != JsonValue::Type::Object) continue;
                const JsonValue* rawId = raw.Find("id");
                if (rawId != nullptr && rawId->type == JsonValue::Type::String && rawId->str == c.id) {
                    entry = raw;
                    fromRaw = true;
                    break;
                }
            }
        }
        int rawMaxLevel = 0;
        if (fromRaw) {
            if (const JsonValue* rml = entry.Find("max_level"); rml && rml->type == JsonValue::Type::Number) {
                rawMaxLevel = static_cast<int>(rml->number);
            }
        }
        int metaMaxLevel = 0;
        if (auto it = data.pcMeta.find("pc_card_max_level:" + c.id); it != data.pcMeta.end()) {
            char* end = nullptr;
            const long v = std::strtol(it->second.c_str(), &end, 10);
            if (end != nullptr && *end == '\0' && !it->second.empty()) {
                metaMaxLevel = static_cast<int>(v);
            }
        }
        const int matMaxLevel = MapIntOr(data.materials, "unlocked_star:" + c.id, 0);
        const int effMaxLevel = std::max({c.star, rawMaxLevel, metaMaxLevel, matMaxLevel});
        const int effMaxShape = std::max({c.shape, c.maxShape, MapIntOr(data.materials, "unlocked_shape:" + c.id, 0)});

        SetKey(entry, "id", MakeString(c.id));
        SetKey(entry, "level", MakeNumber(static_cast<double>(c.star)));
        SetKey(entry, "shape", MakeNumber(static_cast<double>(c.shape)));
        SetKey(entry, "skill", MakeNumber(static_cast<double>(c.skill)));
        SetKey(entry, "max_level", MakeNumber(static_cast<double>(effMaxLevel)));
        SetKey(entry, "max_shape", MakeNumber(static_cast<double>(effMaxShape)));
        cardsArr.arr.push_back(std::move(entry));
    }
    SetKey(root, "unlocked_cards", std::move(cardsArr));

    // completed_levels
    JsonValue completed = MakeArray();
    std::vector<std::string> completedAdded;
    auto addCompleted = [&](const std::string& id) {
        if (std::find(completedAdded.begin(), completedAdded.end(), id) != completedAdded.end()) {
            return;
        }
        if (data.clearedLevels.find(id) == data.clearedLevels.end()) {
            return;
        }
        completedAdded.push_back(id);
        completed.arr.push_back(MakeString(id));
    };
    JsonValue rawCompletedOrder;
    if (LoadMetaJson(data, "pc_completed_levels_order_json", rawCompletedOrder) &&
        rawCompletedOrder.type == JsonValue::Type::Array) {
        for (const auto& e : rawCompletedOrder.arr) {
            if (e.type == JsonValue::Type::String) {
                addCompleted(e.str);
            }
        }
    }
    std::vector<std::string> completedRest;
    for (const auto& kv : data.clearedLevels) {
        if (std::find(completedAdded.begin(), completedAdded.end(), kv.first) == completedAdded.end()) {
            completedRest.push_back(kv.first);
        }
    }
    std::sort(completedRest.begin(), completedRest.end());
    for (const auto& id : completedRest) {
        addCompleted(id);
    }
    SetKey(root, "completed_levels", std::move(completed));

    // inventory (filter synthetic C++ material keys)
    JsonValue inventory = MakeArray();
    std::vector<std::string> invAdded;
    auto addInventory = [&](const std::string& id, int amount) {
        if (std::find(invAdded.begin(), invAdded.end(), id) != invAdded.end()) {
            return;
        }
        invAdded.push_back(id);
        JsonValue entry = MakeObject();
        SetKey(entry, "id", MakeString(id));
        SetKey(entry, "amount", MakeNumber(static_cast<double>(amount)));
        inventory.arr.push_back(std::move(entry));
    };
    JsonValue rawInvOrder;
    if (LoadMetaJson(data, "pc_inventory_order_json", rawInvOrder) &&
        rawInvOrder.type == JsonValue::Type::Array) {
        for (const auto& e : rawInvOrder.arr) {
            if (e.type != JsonValue::Type::Object) continue;
            const JsonValue* idv = e.Find("id");
            if (idv == nullptr || idv->type != JsonValue::Type::String) continue;
            const std::string& id = idv->str;
            if (IsSyntheticMaterialKey(id)) continue;
            auto it = data.materials.find(id);
            if (it == data.materials.end()) continue;
            addInventory(id, it->second);
        }
    }
    std::vector<std::string> invRest;
    for (const auto& kv : data.materials) {
        if (IsSyntheticMaterialKey(kv.first)) continue;
        if (std::find(invAdded.begin(), invAdded.end(), kv.first) != invAdded.end()) continue;
        invRest.push_back(kv.first);
    }
    std::sort(invRest.begin(), invRest.end());
    for (const auto& id : invRest) {
        addInventory(id, data.materials.find(id)->second);
    }
    if (!MapHas(data.materials, "camp_coin") && !MapHas(data.materials, "less_camp_coin") &&
        data.campCurrency != 0) {
        addInventory("camp_coin", data.campCurrency);
    }
    SetKey(root, "inventory", std::move(inventory));

    // unlocked_items
    JsonValue ui = MakeObject();
    JsonValue rawItems;
    const bool hasRawItems =
        LoadMetaJson(data, "pc_unlocked_items_json", rawItems) &&
        rawItems.type == JsonValue::Type::Object;
    if (hasRawItems) {
        ui = rawItems;
    }
    {
        int maxCardLevel = 0;
        if (MapHas(data.materials, "max_card_level")) {
            maxCardLevel = MapIntOr(data.materials, "max_card_level", 0);
        } else if (MetaInt(data, "pc_item_max_card_level", maxCardLevel)) {
            // Preserves exact reset_file 0 or imported max_card_level (e.g. 16 / 13).
        } else if (const JsonValue* rawMcl = ui.Find("max_card_level");
                   rawMcl && rawMcl->type == JsonValue::Type::Number) {
            maxCardLevel = static_cast<int>(rawMcl->number);
        }
        SetKey(ui, "max_card_level", MakeNumber(static_cast<double>(maxCardLevel)));
        SetKey(ui, "max_skill_level", MakeNumber(static_cast<double>(data.maxSkillLevel)));
        int maxGemLevel = 0;
        if (MapHas(data.materials, "max_gem_level")) {
            maxGemLevel = MapIntOr(data.materials, "max_gem_level", 0);
        } else if (MetaInt(data, "pc_item_max_gem_level", maxGemLevel)) {
            // Preserves exact reset_file 0 or imported max_gem_level (e.g. 15 / 10).
        } else if (const JsonValue* rawMgl = ui.Find("max_gem_level");
                   rawMgl && rawMgl->type == JsonValue::Type::Number) {
            maxGemLevel = static_cast<int>(rawMgl->number);
        }
        SetKey(ui, "max_gem_level", MakeNumber(static_cast<double>(maxGemLevel)));
        int maxSlot = 5;
        if (MapHas(data.materials, "max_deck_slots")) {
            maxSlot = MapIntOr(data.materials, "max_deck_slots", 5);
        } else if (const JsonValue* rawSlot = ui.Find("max_slot")) {
            if (rawSlot->type == JsonValue::Type::Number) {
                maxSlot = static_cast<int>(rawSlot->number);
            }
        }
        SetKey(ui, "max_slot", MakeNumber(static_cast<double>(maxSlot)));
        JsonValue rawMaxShape;
        if (LoadMetaJson(data, "pc_item_max_shape_json", rawMaxShape) &&
            rawMaxShape.type == JsonValue::Type::Array) {
            SetKey(ui, "max_shape", std::move(rawMaxShape));
        } else if (ui.Find("max_shape") == nullptr) {
            SetKey(ui, "max_shape", MakeArray());
        }
        if (auto it = data.pcMeta.find("pc_item_shovel"); it != data.pcMeta.end()) {
            SetKey(ui, "shovel", MakeString(it->second));
        } else if (ui.Find("shovel") == nullptr) {
            SetKey(ui, "shovel", MakeString("normal"));
        }
        SetKey(ui, "elite_unlocked", MakeBool(data.eliteUnlocked));
        if (auto it = data.settings.find("pc_mario_mouse_killed"); it != data.settings.end()) {
            SetKey(ui, "mario_mouse_killed", MakeBool(it->second));
        } else if (ui.Find("mario_mouse_killed") == nullptr) {
            SetKey(ui, "mario_mouse_killed", MakeBool(false));
        }
        if (auto it = data.settings.find("pc_arno_killed"); it != data.settings.end()) {
            SetKey(ui, "arno_killed", MakeBool(it->second));
        } else if (ui.Find("arno_killed") == nullptr) {
            SetKey(ui, "arno_killed", MakeBool(false));
        }
    }
    SetKey(root, "unlocked_items", std::move(ui));

    // unlocked_weapons
    JsonValue rawWeapons;
    const bool hasRawWeapons =
        LoadMetaJson(data, "pc_unlocked_weapons_json", rawWeapons) &&
        rawWeapons.type == JsonValue::Type::Array;
    JsonValue weaponsArr = MakeArray();
    std::vector<std::string> weaponsAdded;
    auto addWeaponEntry = [&](const std::string& id, const JsonValue* rawEntry) {
        if (id.empty()) return;
        if (std::find(weaponsAdded.begin(), weaponsAdded.end(), id) != weaponsAdded.end()) return;
        if (!IsWeaponUnlockedInSave(data, id)) return;
        weaponsAdded.push_back(id);
        if (rawEntry != nullptr) {
            weaponsArr.arr.push_back(*rawEntry);
        } else {
            JsonValue entry = MakeObject();
            SetKey(entry, "id", MakeString(id));
            weaponsArr.arr.push_back(std::move(entry));
        }
    };
    if (hasRawWeapons) {
        for (const auto& raw : rawWeapons.arr) {
            if (raw.type == JsonValue::Type::Object) {
                const JsonValue* idv = raw.Find("id");
                if (idv != nullptr && idv->type == JsonValue::Type::String) {
                    addWeaponEntry(idv->str, &raw);
                }
            } else if (raw.type == JsonValue::Type::String) {
                addWeaponEntry(raw.str, nullptr);
            }
        }
    }
    for (int i = 0; i < 18; ++i) {
        addWeaponEntry(kWeaponIds[i], nullptr);
    }
    {
        std::vector<std::string> extraWeapons;
        for (const auto& kv : data.settings) {
            static const std::string kPrefix = "weapon:";
            if (!kv.second) continue;
            if (kv.first.compare(0, kPrefix.size(), kPrefix) != 0) continue;
            const std::string id = kv.first.substr(kPrefix.size());
            if (std::find(weaponsAdded.begin(), weaponsAdded.end(), id) != weaponsAdded.end()) continue;
            extraWeapons.push_back(id);
        }
        std::sort(extraWeapons.begin(), extraWeapons.end());
        for (const auto& id : extraWeapons) {
            addWeaponEntry(id, nullptr);
        }
    }
    if (!hasRawWeapons && weaponsArr.arr.empty()) {
        JsonValue entry = MakeObject();
        SetKey(entry, "id", MakeString("long_bao_gun"));
        weaponsArr.arr.push_back(std::move(entry));
    }
    SetKey(root, "unlocked_weapons", std::move(weaponsArr));

    // unlocked_gems
    JsonValue rawGems;
    const bool hasRawGems =
        LoadMetaJson(data, "pc_unlocked_gems_json", rawGems) &&
        rawGems.type == JsonValue::Type::Array;
    JsonValue gemsArr = MakeArray();
    std::vector<std::string> gemsAdded;
    auto addGemEntry = [&](const std::string& id, const JsonValue* rawEntry) {
        if (id.empty()) return;
        if (std::find(gemsAdded.begin(), gemsAdded.end(), id) != gemsAdded.end()) return;
        if (!IsGemUnlockedInSave(data, id)) return;
        gemsAdded.push_back(id);
        JsonValue entry = MakeObject();
        if (rawEntry != nullptr && rawEntry->type == JsonValue::Type::Object) {
            entry = *rawEntry;
        }
        int rawMaxGemLv = 0;
        if (const JsonValue* rml = entry.Find("max_level"); rml && rml->type == JsonValue::Type::Number) {
            rawMaxGemLv = static_cast<int>(rml->number);
        }
        SetKey(entry, "id", MakeString(id));
        const int level = MapIntOr(data.materials, "gem_lv:" + id, 0);
        const int effMaxGemLv = std::max({level, rawMaxGemLv, MapIntOr(data.materials, "gem_max_lv:" + id, 0)});
        SetKey(entry, "level", MakeNumber(static_cast<double>(level)));
        SetKey(entry, "max_level", MakeNumber(static_cast<double>(effMaxGemLv)));
        gemsArr.arr.push_back(std::move(entry));
    };
    if (hasRawGems) {
        for (const auto& raw : rawGems.arr) {
            if (raw.type != JsonValue::Type::Object) continue;
            const JsonValue* idv = raw.Find("id");
            if (idv != nullptr && idv->type == JsonValue::Type::String) {
                addGemEntry(idv->str, &raw);
            }
        }
    }
    for (int i = 0; i < 18; ++i) {
        addGemEntry(kGemIds[i], nullptr);
    }
    {
        std::vector<std::string> extraGems;
        for (const auto& kv : data.settings) {
            static const std::string kPrefix = "gem:";
            if (!kv.second) continue;
            if (kv.first.compare(0, kPrefix.size(), kPrefix) != 0) continue;
            const std::string id = kv.first.substr(kPrefix.size());
            if (std::find(gemsAdded.begin(), gemsAdded.end(), id) != gemsAdded.end()) continue;
            extraGems.push_back(id);
        }
        std::sort(extraGems.begin(), extraGems.end());
        for (const auto& id : extraGems) {
            addGemEntry(id, nullptr);
        }
    }
    SetKey(root, "unlocked_gems", std::move(gemsArr));

    // equipped_items
    JsonValue equipped = MakeObject();
    static const char* const kSlots[3] = {"main_weapon", "secondary_weapon", "super_weapon"};
    for (int s = 0; s < 3; ++s) {
        const std::string slot = kSlots[s];
        std::string weaponId;
        const int numId = MapIntOr(data.materials, "equip_slot:" + slot, 0);
        if (numId > 0) {
            const char* wid = WeaponIdByNumeric(numId);
            if (wid != nullptr) {
                weaponId = wid;
            }
        }
        if (weaponId.empty() && slot == "main_weapon" && !data.equippedWeapon.empty() &&
            !MapHas(data.materials, "equip_slot:main_weapon")) {
            weaponId = data.equippedWeapon;
        }
        JsonValue gems = MakeArray();
        bool hasExplicitSlotKeys = false;
        for (int i = 0; i < 3; ++i) {
            const std::string slotKey = "equip_gem_n:" + slot + ":" + std::to_string(i);
            if (MapHas(data.materials, slotKey)) {
                hasExplicitSlotKeys = true;
            }
            const int gid = MapIntOr(data.materials, slotKey, 0);
            if (gid > 0) {
                const char* gemId = GemIdByNumeric(gid);
                if (gemId != nullptr && *gemId != '\0') {
                    gems.arr.push_back(MakeString(gemId));
                }
            }
        }
        if (gems.arr.empty() && !hasExplicitSlotKeys) {
            const int firstGem = MapIntOr(data.materials, "equip_gem:" + slot, 0);
            if (firstGem > 0) {
                const char* gemId = GemIdByNumeric(firstGem);
                if (gemId != nullptr && *gemId != '\0') {
                    gems.arr.push_back(MakeString(gemId));
                }
            }
        }
        JsonValue slotObj = MakeObject();
        SetKey(slotObj, "id", MakeString(weaponId));
        SetKey(slotObj, "gems", std::move(gems));
        SetKey(equipped, slot, std::move(slotObj));
    }
    SetKey(root, "equipped_items", std::move(equipped));

    // saved_decks (6 decks; first mirrors activeDeck, full raw copy preserved)
    JsonValue rawDecks;
    const bool hasRawDecks =
        LoadMetaJson(data, "pc_saved_decks_json", rawDecks) &&
        rawDecks.type == JsonValue::Type::Array;
    JsonValue decksArr = MakeArray();
    static const char* const kDeckNames[6] = {
        "\xE5\x8D\xA1\xE7\xBB\x84" "1",
        "\xE5\x8D\xA1\xE7\xBB\x84" "2",
        "\xE5\x8D\xA1\xE7\xBB\x84" "3",
        "\xE5\x8D\xA1\xE7\xBB\x84" "4",
        "\xE5\x8D\xA1\xE7\xBB\x84" "5",
        "\xE5\x8D\xA1\xE7\xBB\x84" "6",
    };
    for (int i = 0; i < 6; ++i) {
        JsonValue entry = MakeObject();
        bool haveRawEntry = false;
        if (hasRawDecks && i < static_cast<int>(rawDecks.arr.size()) &&
            rawDecks.arr[static_cast<size_t>(i)].type == JsonValue::Type::Object) {
            entry = rawDecks.arr[static_cast<size_t>(i)];
            haveRawEntry = true;
        }
        const JsonValue* nameVal = entry.Find("name");
        if (nameVal == nullptr || nameVal->type != JsonValue::Type::String) {
            SetKey(entry, "name", MakeString(kDeckNames[i]));
        }
        const JsonValue* cidVal = entry.Find("card_id");
        if (cidVal == nullptr || cidVal->type != JsonValue::Type::Array) {
            SetKey(entry, "card_id", MakeArray());
            cidVal = entry.Find("card_id");
        }
        if (i == 0) {
            std::vector<std::string> filtered;
            for (const auto& ce : cidVal->arr) {
                if (ce.type == JsonValue::Type::String && !ce.str.empty()) {
                    filtered.push_back(ce.str);
                }
            }
            const bool rawMatches = haveRawEntry && filtered == data.activeDeck;
            if (!rawMatches) {
                JsonValue arr = MakeArray();
                for (const auto& id : data.activeDeck) {
                    arr.arr.push_back(MakeString(id));
                }
                SetKey(entry, "card_id", std::move(arr));
            }
        }
        decksArr.arr.push_back(std::move(entry));
    }
    SetKey(root, "saved_decks", std::move(decksArr));

    // tasks
    JsonValue tasksArr = MakeArray();
    JsonValue rawTasks;
    const bool hasRawTasks =
        LoadMetaJson(data, "pc_tasks_json", rawTasks) &&
        rawTasks.type == JsonValue::Type::Array;
    std::vector<std::string> taskIdsAdded;
    auto resolveTaskState = [&](const std::string& id, const std::string& fallback) -> std::string {
        if (SettingOr(data, "task_claimed:" + id, false)) return "claimed";
        if (SettingOr(data, "task_completed:" + id, false)) return "completed";
        if (SettingOr(data, "task_viewed:" + id, false)) {
            return (fallback == "completed" || fallback == "claimed") ? fallback : "in_progress";
        }
        return fallback.empty() ? "new" : fallback;
    };
    if (hasRawTasks) {
        for (const auto& t : rawTasks.arr) {
            JsonValue entry = t;
            if (entry.type == JsonValue::Type::Object) {
                const JsonValue* idv = entry.Find("id");
                if (idv != nullptr && idv->type == JsonValue::Type::String) {
                    taskIdsAdded.push_back(idv->str);
                    std::string rawState = "new";
                    if (const JsonValue* st = entry.Find("state"); st && st->type == JsonValue::Type::String) {
                        rawState = st->str;
                    }
                    SetKey(entry, "state", MakeString(resolveTaskState(idv->str, rawState)));
                }
            }
            tasksArr.arr.push_back(std::move(entry));
        }
    }
    {
        std::vector<std::string> unlockedTasks;
        for (const auto& kv : data.settings) {
            static const std::string kPrefix = "task_unlocked:";
            if (!kv.second) continue;
            if (kv.first.compare(0, kPrefix.size(), kPrefix) != 0) continue;
            const std::string id = kv.first.substr(kPrefix.size());
            if (std::find(taskIdsAdded.begin(), taskIdsAdded.end(), id) != taskIdsAdded.end()) continue;
            unlockedTasks.push_back(id);
        }
        std::sort(unlockedTasks.begin(), unlockedTasks.end());
        for (const auto& id : unlockedTasks) {
            JsonValue entry = MakeObject();
            SetKey(entry, "id", MakeString(id));
            JsonValue progress = MakeArray();
            progress.arr.push_back(MakeNumber(0));
            SetKey(entry, "progress", std::move(progress));
            SetKey(entry, "state", MakeString(resolveTaskState(id, "new")));
            tasksArr.arr.push_back(std::move(entry));
            taskIdsAdded.push_back(id);
        }
    }
    SetKey(root, "tasks", std::move(tasksArr));

    // completed_tasks
    JsonValue completedTasksArr = MakeArray();
    JsonValue rawCompletedTasks;
    const bool hasRawCompletedTasks =
        LoadMetaJson(data, "pc_completed_tasks_json", rawCompletedTasks) &&
        rawCompletedTasks.type == JsonValue::Type::Array;
    std::vector<std::string> completedTaskIds;
    if (hasRawCompletedTasks) {
        for (const auto& t : rawCompletedTasks.arr) {
            if (t.type == JsonValue::Type::String) {
                completedTaskIds.push_back(t.str);
            }
            completedTasksArr.arr.push_back(t);
        }
    }
    {
        std::vector<std::string> claimed;
        for (const auto& kv : data.settings) {
            static const std::string kPrefix = "task_claimed:";
            if (!kv.second) continue;
            if (kv.first.compare(0, kPrefix.size(), kPrefix) != 0) continue;
            const std::string id = kv.first.substr(kPrefix.size());
            if (std::find(completedTaskIds.begin(), completedTaskIds.end(), id) != completedTaskIds.end()) {
                continue;
            }
            claimed.push_back(id);
        }
        std::sort(claimed.begin(), claimed.end());
        for (const auto& id : claimed) {
            completedTasksArr.arr.push_back(MakeString(id));
            completedTaskIds.push_back(id);
        }
    }
    SetKey(root, "completed_tasks", std::move(completedTasksArr));

    // attires (unlocked + equipped state derived from SaveData)
    std::vector<std::string> equippedAttireIds;
    {
        const int playerAttireNum = MapIntOr(data.materials, "equip_player_attire", 0);
        const AttireEntry* pa = AttireByNumeric(playerAttireNum);
        if (pa != nullptr && std::strcmp(pa->targetCard, "player") == 0) {
            equippedAttireIds.push_back(pa->id);
        }
        for (const auto& c : data.cards) {
            if (c.attireId <= 0) continue;
            const AttireEntry* a = AttireByNumeric(c.attireId);
            if (a != nullptr && c.id == a->targetCard) {
                equippedAttireIds.push_back(a->id);
            }
        }
    }
    auto isAttireEquippedNow = [&](const std::string& id) {
        return std::find(equippedAttireIds.begin(), equippedAttireIds.end(), id) !=
               equippedAttireIds.end();
    };
    JsonValue attiresArr = MakeArray();
    std::vector<std::string> attiresAdded;
    auto addAttireEntry = [&](const std::string& id, const JsonValue* rawEntry) {
        if (id.empty()) return;
        if (std::find(attiresAdded.begin(), attiresAdded.end(), id) != attiresAdded.end()) return;
        if (!IsAttireUnlockedInSave(data, id)) return;
        attiresAdded.push_back(id);
        JsonValue entry = MakeObject();
        if (rawEntry != nullptr && rawEntry->type == JsonValue::Type::Object) {
            entry = *rawEntry;
        }
        SetKey(entry, "attire_id", MakeString(id));
        SetKey(entry, "state", MakeString(isAttireEquippedNow(id) ? "equipped" : "unequipped"));
        attiresArr.arr.push_back(std::move(entry));
    };
    JsonValue rawAttires;
    const bool hasRawAttires =
        LoadMetaJson(data, "pc_attires_json", rawAttires) &&
        rawAttires.type == JsonValue::Type::Array;
    if (hasRawAttires) {
        for (const auto& raw : rawAttires.arr) {
            if (raw.type != JsonValue::Type::Object) continue;
            const JsonValue* idv = raw.Find("attire_id");
            if (idv != nullptr && idv->type == JsonValue::Type::String) {
                addAttireEntry(idv->str, &raw);
            }
        }
    }
    for (int i = 0; i < 26; ++i) {
        addAttireEntry(kAttires[i].id, nullptr);
    }
    {
        std::vector<std::string> extraAttires;
        for (const auto& kv : data.settings) {
            static const std::string kPrefix = "attire:";
            if (!kv.second) continue;
            if (kv.first.compare(0, kPrefix.size(), kPrefix) != 0) continue;
            const std::string id = kv.first.substr(kPrefix.size());
            if (std::find(attiresAdded.begin(), attiresAdded.end(), id) != attiresAdded.end()) continue;
            extraAttires.push_back(id);
        }
        std::sort(extraAttires.begin(), extraAttires.end());
        for (const auto& id : extraAttires) {
            addAttireEntry(id, nullptr);
        }
    }
    SetKey(root, "attires", std::move(attiresArr));

    // equipped_cookbook
    JsonValue cookbook = MakeArray();
    for (int slot = 0; slot < 3; ++slot) {
        JsonValue tier = MakeArray();
        for (const auto& item : data.equippedCookbook[slot]) {
            tier.arr.push_back(MakeString(item));
        }
        cookbook.arr.push_back(std::move(tier));
    }
    SetKey(root, "equipped_cookbook", std::move(cookbook));

    return SerializeJson(root);
}

bool SaveManager::SaveToFile(const std::string& path, const SaveData& data, std::string* errOut) {
    return WriteJsonAtomically(path, Serialize(data), errOut);
}

bool SaveManager::LoadFromFile(const std::string& path, SaveData& out, std::string* errOut) {
    std::string text;
    if (!ReadWholeFile(path, text)) {
        SetErr(errOut, "cannot open/read save file: " + path);
        return false;
    }
    if (!Deserialize(text, out)) {
        SetErr(errOut, "corrupt or invalid save JSON: " + path);
        return false;
    }
    return true;
}

bool SaveManager::SaveUpstreamV19ToFile(const std::string& path, const SaveData& data,
                                        std::string* errOut) {
    return WriteJsonAtomically(path, SerializeUpstreamV19(data), errOut);
}

} // namespace fvm
