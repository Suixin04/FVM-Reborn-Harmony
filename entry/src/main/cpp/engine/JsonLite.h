#pragma once

#include <cstdint>
#include <string>
#include <unordered_map>
#include <vector>

namespace fvm {

// Exception-free (-fno-exceptions) lightweight JSON DOM & lenient parser.
// Tolerates trailing commas (required for upstream level_data/tower/tower-19-2.json)
// and trailing NUL bytes (present in GameMaker level JSON files).
struct JsonValue {
    enum class Type : uint8_t {
        Null = 0,
        Bool,
        Number,
        String,
        Array,
        Object,
    };

    Type type = Type::Null;
    bool boolVal = false;
    double numVal = 0.0;
    std::string strVal;
    std::vector<JsonValue> arrVal;
    std::unordered_map<std::string, JsonValue> objVal;

    bool IsNull() const { return type == Type::Null; }
    bool IsBool() const { return type == Type::Bool; }
    bool IsNumber() const { return type == Type::Number; }
    bool IsString() const { return type == Type::String; }
    bool IsArray() const { return type == Type::Array; }
    bool IsObject() const { return type == Type::Object; }

    bool AsBool(bool def = false) const { return type == Type::Bool ? boolVal : def; }
    double AsDouble(double def = 0.0) const { return type == Type::Number ? numVal : def; }
    float AsFloat(float def = 0.0f) const { return type == Type::Number ? static_cast<float>(numVal) : def; }
    int AsInt(int def = 0) const { return type == Type::Number ? static_cast<int>(numVal) : def; }
    const std::string& AsString() const {
        static const std::string kEmpty;
        return type == Type::String ? strVal : kEmpty;
    }
    std::string AsStringOr(const std::string& def) const {
        return type == Type::String ? strVal : def;
    }

    const JsonValue* Get(const std::string& key) const {
        if (type != Type::Object) return nullptr;
        auto it = objVal.find(key);
        return it != objVal.end() ? &it->second : nullptr;
    }

    std::string GetString(const std::string& key, const std::string& def = "") const {
        const JsonValue* v = Get(key);
        return (v && v->IsString()) ? v->strVal : def;
    }
    double GetDouble(const std::string& key, double def = 0.0) const {
        const JsonValue* v = Get(key);
        return (v && v->IsNumber()) ? v->numVal : def;
    }
    float GetFloat(const std::string& key, float def = 0.0f) const {
        return static_cast<float>(GetDouble(key, def));
    }
    int GetInt(const std::string& key, int def = 0) const {
        const JsonValue* v = Get(key);
        return (v && v->IsNumber()) ? static_cast<int>(v->numVal) : def;
    }
    bool GetBool(const std::string& key, bool def = false) const {
        const JsonValue* v = Get(key);
        return (v && v->IsBool()) ? v->boolVal : def;
    }
};

bool ParseJsonLenient(const char* data, size_t len, JsonValue& out, std::string* errOut = nullptr);
bool ParseJsonLenient(const std::string& text, JsonValue& out, std::string* errOut = nullptr);

} // namespace fvm
