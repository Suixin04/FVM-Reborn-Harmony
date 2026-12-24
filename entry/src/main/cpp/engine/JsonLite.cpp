#include "engine/JsonLite.h"

#include <cmath>
#include <cstdlib>
#include <cstring>

namespace fvm {

namespace {

class Parser {
public:
    Parser(const char* data, size_t len, std::string* err)
        : data_(data), len_(len), err_(err) {
        // Strip UTF-8 BOM if present
        if (len_ >= 3 &&
            static_cast<unsigned char>(data_[0]) == 0xEF &&
            static_cast<unsigned char>(data_[1]) == 0xBB &&
            static_cast<unsigned char>(data_[2]) == 0xBF) {
            pos_ = 3;
        }
        // Strip trailing NUL bytes
        while (len_ > pos_ && data_[len_ - 1] == '\0') {
            --len_;
        }
    }

    bool ParseRoot(JsonValue& out) {
        SkipWs();
        if (!ParseValue(out, 0)) {
            return false;
        }
        SkipWs();
        return true;
    }

private:
    static constexpr int kMaxDepth = 96;

    void SetError(const char* msg) {
        if (err_ && err_->empty()) {
            *err_ = msg;
        }
    }

    void SkipWs() {
        while (pos_ < len_) {
            const char c = data_[pos_];
            if (c == ' ' || c == '\t' || c == '\r' || c == '\n') {
                ++pos_;
            } else {
                break;
            }
        }
    }

    bool ParseValue(JsonValue& out, int depth) {
        if (depth > kMaxDepth) {
            SetError("JSON nesting depth exceeded");
            return false;
        }
        SkipWs();
        if (pos_ >= len_) {
            SetError("Unexpected EOF");
            return false;
        }
        const char c = data_[pos_];
        if (c == '{') return ParseObject(out, depth + 1);
        if (c == '[') return ParseArray(out, depth + 1);
        if (c == '"') {
            out = JsonValue{};
            out.type = JsonValue::Type::String;
            return ParseString(out.strVal);
        }
        if (c == 't' && pos_ + 4 <= len_ && std::memcmp(data_ + pos_, "true", 4) == 0) {
            pos_ += 4;
            out = JsonValue{};
            out.type = JsonValue::Type::Bool;
            out.boolVal = true;
            return true;
        }
        if (c == 'f' && pos_ + 5 <= len_ && std::memcmp(data_ + pos_, "false", 5) == 0) {
            pos_ += 5;
            out = JsonValue{};
            out.type = JsonValue::Type::Bool;
            out.boolVal = false;
            return true;
        }
        if (c == 'n' && pos_ + 4 <= len_ && std::memcmp(data_ + pos_, "null", 4) == 0) {
            pos_ += 4;
            out = JsonValue{};
            out.type = JsonValue::Type::Null;
            return true;
        }
        if (c == '-' || (c >= '0' && c <= '9')) {
            return ParseNumber(out);
        }
        SetError("Invalid JSON token");
        return false;
    }

    static void AppendUtf8(std::string& dst, uint32_t cp) {
        if (cp <= 0x7Fu) {
            dst.push_back(static_cast<char>(cp));
        } else if (cp <= 0x7FFu) {
            dst.push_back(static_cast<char>(0xC0u | (cp >> 6)));
            dst.push_back(static_cast<char>(0x80u | (cp & 0x3Fu)));
        } else if (cp <= 0xFFFFu) {
            dst.push_back(static_cast<char>(0xE0u | (cp >> 12)));
            dst.push_back(static_cast<char>(0x80u | ((cp >> 6) & 0x3Fu)));
            dst.push_back(static_cast<char>(0x80u | (cp & 0x3Fu)));
        } else {
            dst.push_back(static_cast<char>(0xF0u | (cp >> 18)));
            dst.push_back(static_cast<char>(0x80u | ((cp >> 12) & 0x3Fu)));
            dst.push_back(static_cast<char>(0x80u | ((cp >> 6) & 0x3Fu)));
            dst.push_back(static_cast<char>(0x80u | (cp & 0x3Fu)));
        }
    }

    bool ParseHex4(uint32_t& out) {
        if (pos_ + 4 > len_) return false;
        uint32_t v = 0;
        for (int i = 0; i < 4; ++i) {
            const char c = data_[pos_++];
            v <<= 4;
            if (c >= '0' && c <= '9') v |= static_cast<uint32_t>(c - '0');
            else if (c >= 'a' && c <= 'f') v |= static_cast<uint32_t>(10 + (c - 'a'));
            else if (c >= 'A' && c <= 'F') v |= static_cast<uint32_t>(10 + (c - 'A'));
            else return false;
        }
        out = v;
        return true;
    }

    bool ParseString(std::string& out) {
        if (pos_ >= len_ || data_[pos_] != '"') {
            SetError("Expected '\"'");
            return false;
        }
        ++pos_;
        out.clear();
        while (pos_ < len_) {
            const char c = data_[pos_++];
            if (c == '"') {
                return true;
            }
            if (c == '\\') {
                if (pos_ >= len_) {
                    SetError("Unterminated escape");
                    return false;
                }
                const char esc = data_[pos_++];
                switch (esc) {
                    case '"': out.push_back('"'); break;
                    case '\\': out.push_back('\\'); break;
                    case '/': out.push_back('/'); break;
                    case 'b': out.push_back('\b'); break;
                    case 'f': out.push_back('\f'); break;
                    case 'n': out.push_back('\n'); break;
                    case 'r': out.push_back('\r'); break;
                    case 't': out.push_back('\t'); break;
                    case 'u': {
                        uint32_t cp = 0;
                        if (!ParseHex4(cp)) {
                            SetError("Invalid \\uXXXX escape");
                            return false;
                        }
                        // Surrogate pair handling
                        if (cp >= 0xD800u && cp <= 0xDBFFu &&
                            pos_ + 2 <= len_ && data_[pos_] == '\\' && data_[pos_ + 1] == 'u') {
                            pos_ += 2;
                            uint32_t low = 0;
                            if (!ParseHex4(low)) {
                                SetError("Invalid low surrogate");
                                return false;
                            }
                            if (low >= 0xDC00u && low <= 0xDFFFu) {
                                cp = 0x10000u + (((cp - 0xD800u) << 10) | (low - 0xDC00u));
                            }
                        }
                        AppendUtf8(out, cp);
                        break;
                    }
                    default:
                        out.push_back(esc);
                        break;
                }
            } else {
                out.push_back(c);
            }
        }
        SetError("Unterminated string");
        return false;
    }

    bool ParseNumber(JsonValue& out) {
        const size_t start = pos_;
        if (data_[pos_] == '-') ++pos_;
        while (pos_ < len_ && data_[pos_] >= '0' && data_[pos_] <= '9') ++pos_;
        if (pos_ < len_ && data_[pos_] == '.') {
            ++pos_;
            while (pos_ < len_ && data_[pos_] >= '0' && data_[pos_] <= '9') ++pos_;
        }
        if (pos_ < len_ && (data_[pos_] == 'e' || data_[pos_] == 'E')) {
            ++pos_;
            if (pos_ < len_ && (data_[pos_] == '+' || data_[pos_] == '-')) ++pos_;
            while (pos_ < len_ && data_[pos_] >= '0' && data_[pos_] <= '9') ++pos_;
        }
        const size_t n = pos_ - start;
        if (n == 0 || n >= 96) {
            SetError("Invalid number");
            return false;
        }
        char buf[96];
        std::memcpy(buf, data_ + start, n);
        buf[n] = '\0';
        char* endPtr = nullptr;
        const double val = std::strtod(buf, &endPtr);
        if (endPtr != buf + n || !std::isfinite(val)) {
            SetError("Failed to parse number");
            return false;
        }
        out = JsonValue{};
        out.type = JsonValue::Type::Number;
        out.numVal = val;
        return true;
    }

    bool ParseArray(JsonValue& out, int depth) {
        ++pos_; // skip '['
        out = JsonValue{};
        out.type = JsonValue::Type::Array;
        SkipWs();
        if (pos_ < len_ && data_[pos_] == ']') {
            ++pos_;
            return true;
        }
        while (pos_ < len_) {
            SkipWs();
            if (pos_ < len_ && data_[pos_] == ']') { // tolerate trailing comma
                ++pos_;
                return true;
            }
            JsonValue elem;
            if (!ParseValue(elem, depth)) return false;
            out.arrVal.push_back(std::move(elem));
            SkipWs();
            if (pos_ < len_ && data_[pos_] == ',') {
                ++pos_;
                continue;
            }
            if (pos_ < len_ && data_[pos_] == ']') {
                ++pos_;
                return true;
            }
            SetError("Expected ',' or ']' in array");
            return false;
        }
        SetError("Unterminated array");
        return false;
    }

    bool ParseObject(JsonValue& out, int depth) {
        ++pos_; // skip '{'
        out = JsonValue{};
        out.type = JsonValue::Type::Object;
        SkipWs();
        if (pos_ < len_ && data_[pos_] == '}') {
            ++pos_;
            return true;
        }
        while (pos_ < len_) {
            SkipWs();
            if (pos_ < len_ && data_[pos_] == '}') { // tolerate trailing comma
                ++pos_;
                return true;
            }
            std::string key;
            if (!ParseString(key)) return false;
            SkipWs();
            if (pos_ >= len_ || data_[pos_] != ':') {
                SetError("Expected ':' in object");
                return false;
            }
            ++pos_;
            JsonValue val;
            if (!ParseValue(val, depth)) return false;
            out.objVal[std::move(key)] = std::move(val);
            SkipWs();
            if (pos_ < len_ && data_[pos_] == ',') {
                ++pos_;
                continue;
            }
            if (pos_ < len_ && data_[pos_] == '}') {
                ++pos_;
                return true;
            }
            SetError("Expected ',' or '}' in object");
            return false;
        }
        SetError("Unterminated object");
        return false;
    }

    const char* data_ = nullptr;
    size_t len_ = 0;
    size_t pos_ = 0;
    std::string* err_ = nullptr;
};

} // namespace

bool ParseJsonLenient(const char* data, size_t len, JsonValue& out, std::string* errOut) {
    if (!data || len == 0) {
        if (errOut) *errOut = "Empty JSON input";
        return false;
    }
    Parser p(data, len, errOut);
    return p.ParseRoot(out);
}

bool ParseJsonLenient(const std::string& text, JsonValue& out, std::string* errOut) {
    return ParseJsonLenient(text.data(), text.size(), out, errOut);
}

} // namespace fvm
