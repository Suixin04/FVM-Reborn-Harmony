#pragma once

#include "engine/TextAtlasCache.h"

#include <cstdint>
#include <string>
#include <vector>

namespace fvm {

struct RasterizedText {
    int width = 0;
    int height = 0;
    float logicalWidth = 0.0f;
    float logicalHeight = 0.0f;
    std::vector<uint8_t> rgbaPixels;
};

class OhosTextRasterizer {
public:
    OhosTextRasterizer();
    ~OhosTextRasterizer();

    bool RegisterFontFromMemory(const std::string& familyName, const uint8_t* data, size_t size);

    // High-DPI Retina rasterization with bold weight, 8-dir baked outline & drop shadow
    RasterizedText Rasterize(
        const std::string& utf8Text,
        double fontSizePx,
        uint32_t argbColor,
        double maxWidthPx,
        const TextStyleSpec& style = TextStyleSpec::Default(),
        const std::string& fontFamily = ""
    );

private:
    void* fontCollection_ = nullptr; // OH_Drawing_FontCollection*
};

} // namespace fvm
