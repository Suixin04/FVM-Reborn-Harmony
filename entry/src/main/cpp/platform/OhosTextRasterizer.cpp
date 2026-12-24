#include "platform/OhosTextRasterizer.h"
#include "platform/OhosLog.h"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <native_drawing/drawing_bitmap.h>
#include <native_drawing/drawing_canvas.h>
#include <native_drawing/drawing_font_collection.h>
#include <native_drawing/drawing_register_font.h>
#include <native_drawing/drawing_text_typography.h>
#include <native_drawing/drawing_types.h>

namespace fvm {

namespace {

// 2.0x integer-grid supersampling makes 1920x1080 logical UI text razor-sharp on 3K phones/tablets/2in1
constexpr double kSupersample = 2.0;

int MapFontWeight(int weight) {
    if (weight >= 900) return FONT_WEIGHT_900;
    if (weight >= 800) return FONT_WEIGHT_800;
    if (weight >= 700) return FONT_WEIGHT_700;
    if (weight >= 600) return FONT_WEIGHT_600;
    if (weight >= 500) return FONT_WEIGHT_500;
    if (weight <= 300) return FONT_WEIGHT_300;
    return FONT_WEIGHT_400;
}

struct ScopedTypography {
    OH_Drawing_TypographyStyle* typoStyle = nullptr;
    OH_Drawing_TextStyle* txtStyle = nullptr;
    OH_Drawing_TypographyCreate* handler = nullptr;
    OH_Drawing_Typography* typo = nullptr;

    ~ScopedTypography() {
        if (typo) OH_Drawing_DestroyTypography(typo);
        if (handler) OH_Drawing_DestroyTypographyHandler(handler);
        if (txtStyle) OH_Drawing_DestroyTextStyle(txtStyle);
        if (typoStyle) OH_Drawing_DestroyTypographyStyle(typoStyle);
    }
};

void BuildTypography(
    ScopedTypography& out,
    OH_Drawing_FontCollection* fc,
    const std::string& utf8Text,
    double scaledFontSize,
    uint32_t argbColor,
    int ohWeight,
    double layoutWidth,
    bool tabularDigits,
    bool alignCenter,
    const std::string& customFamily
) {
    out.typoStyle = OH_Drawing_CreateTypographyStyle();
    if (alignCenter) {
        OH_Drawing_SetTypographyTextAlign(out.typoStyle, TEXT_ALIGN_CENTER);
    } else {
        OH_Drawing_SetTypographyTextAlign(out.typoStyle, TEXT_ALIGN_LEFT);
    }

    out.txtStyle = OH_Drawing_CreateTextStyle();
    OH_Drawing_SetTextStyleColor(out.txtStyle, argbColor);
    OH_Drawing_SetTextStyleFontSize(out.txtStyle, scaledFontSize);
    OH_Drawing_SetTextStyleFontWeight(out.txtStyle, ohWeight);

    if (!customFamily.empty()) {
        const char* fams[2] = {customFamily.c_str(), "HarmonyOS Sans SC"};
        OH_Drawing_SetTextStyleFontFamilies(out.txtStyle, 2, fams);
    } else if (tabularDigits) {
        const char* fams[2] = {"HarmonyOS Sans Digit", "HarmonyOS Sans SC"};
        OH_Drawing_SetTextStyleFontFamilies(out.txtStyle, 2, fams);
    } else {
        const char* fams[1] = {"HarmonyOS Sans SC"};
        OH_Drawing_SetTextStyleFontFamilies(out.txtStyle, 1, fams);
    }

    out.handler = OH_Drawing_CreateTypographyHandler(out.typoStyle, fc);
    OH_Drawing_TypographyHandlerPushTextStyle(out.handler, out.txtStyle);
    OH_Drawing_TypographyHandlerAddText(out.handler, utf8Text.c_str());

    out.typo = OH_Drawing_CreateTypography(out.handler);
    OH_Drawing_TypographyLayout(out.typo, std::max(16.0, layoutWidth));
}

} // namespace

OhosTextRasterizer::OhosTextRasterizer() {
    fontCollection_ = OH_Drawing_CreateSharedFontCollection();
    if (!fontCollection_) {
        FVM_LOGW("OH_Drawing_CreateSharedFontCollection returned null, falling back to CreateFontCollection");
        fontCollection_ = OH_Drawing_CreateFontCollection();
    }
}

OhosTextRasterizer::~OhosTextRasterizer() {
    if (fontCollection_) {
        OH_Drawing_DestroyFontCollection(static_cast<OH_Drawing_FontCollection*>(fontCollection_));
        fontCollection_ = nullptr;
    }
}

bool OhosTextRasterizer::RegisterFontFromMemory(const std::string& familyName, const uint8_t* data, size_t size) {
    if (!fontCollection_ || !data || size == 0) return false;
    uint32_t ret = OH_Drawing_RegisterFontBuffer(
        static_cast<OH_Drawing_FontCollection*>(fontCollection_),
        familyName.c_str(),
        const_cast<uint8_t*>(data),
        size
    );
    return ret == 0;
}

RasterizedText OhosTextRasterizer::Rasterize(
    const std::string& utf8Text,
    double fontSizePx,
    uint32_t argbColor,
    double maxWidthPx,
    const TextStyleSpec& style,
    const std::string& fontFamily
) {
    RasterizedText out{};
    if (!fontCollection_ || utf8Text.empty()) {
        return out;
    }

    auto* fc = static_cast<OH_Drawing_FontCollection*>(fontCollection_);
    const double scaledSize = std::max(10.0, fontSizePx * kSupersample);
    const double scaledMaxW = std::max(32.0, maxWidthPx * kSupersample);
    const int ohWeight = MapFontWeight(style.fontWeight);
    const bool multiLineCenter = style.alignCenter && (utf8Text.find('\n') != std::string::npos);

    // First pass: left-aligned measurement to find exact tight longestLine width
    ScopedTypography measureTypo;
    BuildTypography(measureTypo, fc, utf8Text, scaledSize, argbColor, ohWeight,
                    scaledMaxW, style.tabularDigits, false, fontFamily);

    const double longestLine = OH_Drawing_TypographyGetLongestLine(measureTypo.typo);
    const double tightW = std::max(4.0, std::min(scaledMaxW, std::ceil(longestLine) + 2.0));
    const double textH = std::max(4.0, std::ceil(OH_Drawing_TypographyGetHeight(measureTypo.typo)));

    // Final fill typography (re-laid out to tightW if multi-line centered so lines center cleanly)
    ScopedTypography fillTypo;
    OH_Drawing_Typography* activeFill = measureTypo.typo;
    if (multiLineCenter) {
        BuildTypography(fillTypo, fc, utf8Text, scaledSize, argbColor, ohWeight,
                        tightW, style.tabularDigits, true, fontFamily);
        activeFill = fillTypo.typo;
    }

    const double outlineR = (style.outlineArgb != 0 && style.outlinePx > 0.05f)
                                ? (static_cast<double>(style.outlinePx) * kSupersample)
                                : 0.0;
    const double shadowY = (style.shadowArgb != 0 && style.shadowOffsetY > 0.05f)
                               ? (static_cast<double>(style.shadowOffsetY) * kSupersample)
                               : 0.0;

    const double padLeft = std::ceil(outlineR) + 4.0;
    const double padTop = std::ceil(outlineR) + 4.0;
    const double padRight = std::ceil(outlineR) + 4.0;
    const double padBottom = std::ceil(std::max(outlineR, outlineR * 0.6 + shadowY)) + 4.0;

    const int bmpW = std::clamp(static_cast<int>(std::ceil(tightW + padLeft + padRight)), 4, 2048);
    const int bmpH = std::clamp(static_cast<int>(std::ceil(textH + padTop + padBottom)), 4, 1024);

    OH_Drawing_Bitmap* bitmap = OH_Drawing_BitmapCreate();
    OH_Drawing_BitmapFormat fmt{COLOR_FORMAT_RGBA_8888, ALPHA_FORMAT_UNPREMUL};
    OH_Drawing_BitmapBuild(bitmap, static_cast<uint32_t>(bmpW), static_cast<uint32_t>(bmpH), &fmt);

    OH_Drawing_Canvas* canvas = OH_Drawing_CanvasCreate();
    OH_Drawing_CanvasBind(canvas, bitmap);
    OH_Drawing_CanvasClear(canvas, 0x00000000);

    const double layoutForPass = multiLineCenter ? tightW : scaledMaxW;

    // 1. Optional baked soft drop-shadow
    if (shadowY > 0.0) {
        ScopedTypography shadowTypo;
        BuildTypography(shadowTypo, fc, utf8Text, scaledSize, style.shadowArgb, ohWeight,
                        layoutForPass, style.tabularDigits, multiLineCenter, fontFamily);
        OH_Drawing_TypographyPaint(shadowTypo.typo, canvas, padLeft, padTop + shadowY);
        if (outlineR > 0.5) {
            OH_Drawing_TypographyPaint(shadowTypo.typo, canvas, padLeft - outlineR * 0.5, padTop + shadowY);
            OH_Drawing_TypographyPaint(shadowTypo.typo, canvas, padLeft + outlineR * 0.5, padTop + shadowY);
        }
    }

    // 2. Optional baked 8-direction ring outline (zero extra GPU draw calls at runtime!)
    if (outlineR > 0.0) {
        ScopedTypography outlineTypo;
        BuildTypography(outlineTypo, fc, utf8Text, scaledSize, style.outlineArgb, ohWeight,
                        layoutForPass, style.tabularDigits, multiLineCenter, fontFamily);
        constexpr double kAngles[8] = {
            0.0, 0.78539816339, 1.57079632679, 2.35619449019,
            3.14159265359, 3.92699081699, 4.71238898038, 5.49778714378
        };
        if (outlineR >= 2.8) {
            const double innerR = outlineR * 0.52;
            for (double a : kAngles) {
                OH_Drawing_TypographyPaint(outlineTypo.typo, canvas,
                                           padLeft + std::cos(a) * innerR,
                                           padTop + std::sin(a) * innerR);
            }
        }
        for (double a : kAngles) {
            OH_Drawing_TypographyPaint(outlineTypo.typo, canvas,
                                       padLeft + std::cos(a) * outlineR,
                                       padTop + std::sin(a) * outlineR);
        }
    }

    // 3. Crisp foreground fill
    OH_Drawing_TypographyPaint(activeFill, canvas, padLeft, padTop);

    void* pixels = OH_Drawing_BitmapGetPixels(bitmap);
    if (pixels) {
        out.width = bmpW;
        out.height = bmpH;
        out.logicalWidth = static_cast<float>(static_cast<double>(bmpW) / kSupersample);
        out.logicalHeight = static_cast<float>(static_cast<double>(bmpH) / kSupersample);
        const size_t byteCount = static_cast<size_t>(bmpW) * static_cast<size_t>(bmpH) * 4;
        out.rgbaPixels.resize(byteCount);
        std::memcpy(out.rgbaPixels.data(), pixels, byteCount);
    }

    OH_Drawing_CanvasDestroy(canvas);
    OH_Drawing_BitmapDestroy(bitmap);
    return out;
}

} // namespace fvm
