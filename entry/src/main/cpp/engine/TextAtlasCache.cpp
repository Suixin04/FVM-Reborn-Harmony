#include "engine/TextAtlasCache.h"

#include <cstdio>
#include <utility>

namespace fvm {

TextAtlasCache::TextAtlasCache(IRenderBackend* renderer, TextRasterizeFn rasterizer)
    : renderer_(renderer) {
    if (rasterizer) {
        styledRasterizer_ = [fn = std::move(rasterizer)](
                                const std::string& utf8,
                                double fontSizePx,
                                uint32_t argbColor,
                                double maxWidthPx,
                                const TextStyleSpec& /*style*/) -> TextBitmap {
            return fn(utf8, fontSizePx, argbColor, maxWidthPx);
        };
    }
}

TextAtlasCache::TextAtlasCache(IRenderBackend* renderer, TextStyledRasterizeFn styledRasterizer)
    : renderer_(renderer), styledRasterizer_(std::move(styledRasterizer)) {}

TextAtlasCache::~TextAtlasCache() {
    Clear();
}

void TextAtlasCache::Clear() {
    if (renderer_) {
        for (auto& kv : cache_) {
            if (kv.second.tex != kInvalidTexture) {
                renderer_->DestroyTexture(kv.second.tex);
            }
        }
    }
    cache_.clear();
}

void TextAtlasCache::EvictIfNeeded() {
    if (!renderer_ || cache_.size() < kMaxEntries) return;
    while (cache_.size() >= (kMaxEntries * 3u) / 4u && !cache_.empty()) {
        auto oldest = cache_.end();
        for (auto it = cache_.begin(); it != cache_.end(); ++it) {
            // NEVER destroy a texture already queued for rendering in the active frame.
            if (it->second.lastFrameId == currentFrameId_) {
                continue;
            }
            if (oldest == cache_.end() || it->second.lastUsedSeq < oldest->second.lastUsedSeq) {
                oldest = it;
            }
        }
        if (oldest == cache_.end()) {
            break; // Every cached texture is pinned by the current frame
        }
        if (oldest->second.tex != kInvalidTexture) {
            renderer_->DestroyTexture(oldest->second.tex);
        }
        cache_.erase(oldest);
    }
}

TextAtlasCache::CachedEntry* TextAtlasCache::GetOrCreate(
    const std::string& utf8,
    double fontSizePx,
    uint32_t argbColor,
    double maxWidthPx,
    const TextStyleSpec& style
) {
    if (!renderer_ || !styledRasterizer_ || utf8.empty()) return nullptr;

    char keyPrefix[128];
    std::snprintf(
        keyPrefix,
        sizeof(keyPrefix),
        "%d|%08x|%d|%d|%08x|%d|%08x|%d|%d%d|",
        static_cast<int>(fontSizePx * 4.0),
        argbColor,
        static_cast<int>(maxWidthPx),
        style.fontWeight,
        style.outlineArgb,
        static_cast<int>(style.outlinePx * 10.0f),
        style.shadowArgb,
        static_cast<int>(style.shadowOffsetY * 10.0f),
        style.tabularDigits ? 1 : 0,
        style.alignCenter ? 1 : 0
    );
    std::string key = std::string(keyPrefix) + utf8;

    auto it = cache_.find(key);
    if (it != cache_.end()) {
        it->second.lastUsedSeq = ++seq_;
        it->second.lastFrameId = currentFrameId_;
        return &it->second;
    }

    TextBitmap bmp = styledRasterizer_(utf8, fontSizePx, argbColor, maxWidthPx, style);
    if (bmp.width <= 0 || bmp.height <= 0 || bmp.rgbaPixels.empty()) {
        return nullptr;
    }
    EvictIfNeeded();
    const TextureHandle tex = renderer_->CreateTextureRGBA8(
        bmp.width, bmp.height, bmp.rgbaPixels.data(), true);
    if (tex == kInvalidTexture) return nullptr;

    CachedEntry ce{};
    ce.tex = tex;
    ce.width = bmp.width;
    ce.height = bmp.height;
    ce.logicalWidth = (bmp.logicalWidth > 0.0f) ? bmp.logicalWidth : static_cast<float>(bmp.width);
    ce.logicalHeight = (bmp.logicalHeight > 0.0f) ? bmp.logicalHeight : static_cast<float>(bmp.height);
    ce.lastUsedSeq = ++seq_;
    ce.lastFrameId = currentFrameId_;
    return &cache_.emplace(std::move(key), ce).first->second;
}

void TextAtlasCache::DrawText(
    const std::string& utf8,
    float x,
    float y,
    double fontSizePx,
    uint32_t argbColor,
    double maxWidthPx,
    float depth,
    bool centerX,
    bool centerY
) {
    DrawTextStyled(utf8, x, y, fontSizePx, argbColor, maxWidthPx,
                   TextStyleSpec::Default(centerX), depth, centerX, centerY);
}

void TextAtlasCache::DrawTextStyled(
    const std::string& utf8,
    float x,
    float y,
    double fontSizePx,
    uint32_t argbColor,
    double maxWidthPx,
    const TextStyleSpec& style,
    float depth,
    bool centerX,
    bool centerY
) {
    CachedEntry* entry = GetOrCreate(utf8, fontSizePx, argbColor, maxWidthPx, style);
    if (!entry) return;

    SpriteDrawCmd cmd{};
    cmd.texture = entry->tex;
    cmd.x = x;
    cmd.y = y;
    cmd.w = entry->logicalWidth;
    cmd.h = entry->logicalHeight;
    cmd.originX = centerX ? 0.5f : 0.0f;
    cmd.originY = centerY ? 0.5f : 0.0f;
    cmd.color = ColorRGBA::White();
    cmd.depth = depth;
    renderer_->Submit(cmd);
}

void TextAtlasCache::DrawTextAligned(
    const std::string& utf8,
    float x,
    float y,
    double fontSizePx,
    uint32_t argbColor,
    double maxWidthPx,
    const TextStyleSpec& style,
    float originX,
    float originY,
    float depth
) {
    CachedEntry* entry = GetOrCreate(utf8, fontSizePx, argbColor, maxWidthPx, style);
    if (!entry) return;

    SpriteDrawCmd cmd{};
    cmd.texture = entry->tex;
    cmd.x = x;
    cmd.y = y;
    cmd.w = entry->logicalWidth;
    cmd.h = entry->logicalHeight;
    cmd.originX = originX;
    cmd.originY = originY;
    cmd.color = ColorRGBA::White();
    cmd.depth = depth;
    renderer_->Submit(cmd);
}

void TextAtlasCache::MeasureText(
    const std::string& utf8,
    double fontSizePx,
    double maxWidthPx,
    const TextStyleSpec& style,
    float& outLogicalW,
    float& outLogicalH
) {
    outLogicalW = 0.0f;
    outLogicalH = 0.0f;
    CachedEntry* entry = GetOrCreate(utf8, fontSizePx, 0xFFFFFFFFu, maxWidthPx, style);
    if (entry) {
        outLogicalW = entry->logicalWidth;
        outLogicalH = entry->logicalHeight;
    }
}

} // namespace fvm
