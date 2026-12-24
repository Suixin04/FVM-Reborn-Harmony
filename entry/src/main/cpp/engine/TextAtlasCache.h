#pragma once

#include "engine/RenderBackend.h"

#include <cstdint>
#include <functional>
#include <string>
#include <unordered_map>
#include <vector>

namespace fvm {

struct TextStyleSpec {
    int fontWeight = 700;              // 400=Regular, 500=Medium, 600=SemiBold, 700=Bold, 800=ExtraBold
    uint32_t outlineArgb = 0xD81A1008; // 0 = no outline
    float outlinePx = 1.6f;            // logical px outline radius
    uint32_t shadowArgb = 0x70000000;  // 0 = no drop shadow
    float shadowOffsetY = 1.5f;        // logical px vertical drop shadow
    bool tabularDigits = false;        // prioritize HarmonyOS Sans Digit for numeric counters
    bool alignCenter = false;          // center multi-line paragraphs internally

    static TextStyleSpec Default(bool centered = false) {
        return {700, 0xDC1B1007u, 1.5f, 0x68000000u, 1.4f, false, centered};
    }
    static TextStyleSpec Title(bool centered = true) {
        return {800, 0xF2221206u, 2.5f, 0x8A000000u, 2.2f, false, centered};
    }
    static TextStyleSpec Button(bool centered = true) {
        return {700, 0xE6231306u, 1.9f, 0x72000000u, 1.6f, false, centered};
    }
    static TextStyleSpec CardCost(bool affordable = true) {
        return affordable
            ? TextStyleSpec{800, 0xC8FFFDF8u, 1.1f, 0u, 0.0f, true, true}
            : TextStyleSpec{800, 0xEAFFF5F5u, 1.3f, 0u, 0.0f, true, true};
    }
    static TextStyleSpec FlameCount() {
        return {800, 0xD8FFFDF6u, 1.3f, 0u, 0.0f, true, true};
    }
    static TextStyleSpec HudDigit(bool centered = true) {
        return {800, 0xEE1A0F05u, 2.1f, 0x80000000u, 1.6f, true, centered};
    }
    static TextStyleSpec InkOnLight(bool centered = false) {
        return {700, 0u, 0.0f, 0u, 0.0f, false, centered};
    }
    static TextStyleSpec CleanInk(bool centered = false, int weight = 700, bool tabular = false) {
        return {weight, 0u, 0.0f, 0u, 0.0f, tabular, centered};
    }
    static TextStyleSpec Body(bool centered = false) {
        return {600, 0xCC140C05u, 1.2f, 0x58000000u, 1.1f, false, centered};
    }
};

struct TextBitmap {
    int width = 0;
    int height = 0;
    float logicalWidth = 0.0f;
    float logicalHeight = 0.0f;
    std::vector<uint8_t> rgbaPixels;
};

using TextRasterizeFn = std::function<TextBitmap(
    const std::string& utf8, double fontSizePx, uint32_t argbColor, double maxWidthPx)>;

using TextStyledRasterizeFn = std::function<TextBitmap(
    const std::string& utf8, double fontSizePx, uint32_t argbColor, double maxWidthPx, const TextStyleSpec& style)>;

// High-DPI LRU texture cache for rendered UTF-8 labels/rich descriptions with baked outlines & shadows.
class TextAtlasCache {
public:
    TextAtlasCache(IRenderBackend* renderer, TextRasterizeFn rasterizer);
    TextAtlasCache(IRenderBackend* renderer, TextStyledRasterizeFn styledRasterizer);
    ~TextAtlasCache();

    void DrawText(
        const std::string& utf8,
        float x,
        float y,
        double fontSizePx,
        uint32_t argbColor,
        double maxWidthPx,
        float depth = -100.0f,
        bool centerX = false,
        bool centerY = false
    );

    void DrawTextStyled(
        const std::string& utf8,
        float x,
        float y,
        double fontSizePx,
        uint32_t argbColor,
        double maxWidthPx,
        const TextStyleSpec& style,
        float depth = -100.0f,
        bool centerX = false,
        bool centerY = false
    );

    void DrawTextAligned(
        const std::string& utf8,
        float x,
        float y,
        double fontSizePx,
        uint32_t argbColor,
        double maxWidthPx,
        const TextStyleSpec& style,
        float originX,
        float originY,
        float depth = -100.0f
    );

    // Measure logical (1920x1080) width & height of a styled string using cache
    void MeasureText(
        const std::string& utf8,
        double fontSizePx,
        double maxWidthPx,
        const TextStyleSpec& style,
        float& outLogicalW,
        float& outLogicalH
    );

    void Clear();

    // Call once at the start of each render frame so textures queued in the active frame cannot be evicted.
    void BeginFrame() { ++currentFrameId_; }
    size_t GetCachedCount() const { return cache_.size(); }

private:
    struct CachedEntry {
        TextureHandle tex = kInvalidTexture;
        int width = 0;
        int height = 0;
        float logicalWidth = 0.0f;
        float logicalHeight = 0.0f;
        uint64_t lastUsedSeq = 0;
        uint64_t lastFrameId = 0;
    };

    static constexpr size_t kMaxEntries = 640;
    CachedEntry* GetOrCreate(
        const std::string& utf8,
        double fontSizePx,
        uint32_t argbColor,
        double maxWidthPx,
        const TextStyleSpec& style
    );
    void EvictIfNeeded();

    IRenderBackend* renderer_ = nullptr;
    TextStyledRasterizeFn styledRasterizer_;
    std::unordered_map<std::string, CachedEntry> cache_;
    uint64_t seq_ = 0;
    uint64_t currentFrameId_ = 1;
};

} // namespace fvm
