#pragma once

#include <algorithm>
#include <cstdint>
#include <string>

namespace fvm {

inline constexpr float kLogicalWidth = 1920.0f;
inline constexpr float kLogicalHeight = 1080.0f;
inline constexpr int kLogicHz = 60;
inline constexpr double kLogicDt = 1.0 / static_cast<double>(kLogicHz);

// FVM-Reborn canonical battle grid constants (from obj_battle/Create_0.gml)
inline constexpr float kGridOffsetX = 695.0f;
inline constexpr float kGridOffsetY = 228.0f;
inline constexpr float kGridCellSizeX = 107.0f;
inline constexpr float kGridCellSizeY = 116.0f;

using TextureHandle = uint32_t;
inline constexpr TextureHandle kInvalidTexture = 0;

enum class ShaderMode : uint8_t {
    Normal = 0,     // Standard alpha-blended sprite
    HitEffect = 1,  // 1:1 port of hit_effect.fsh (additive hit flash)
    HitEffect2 = 2, // 1:1 port of hit_effect_2.fsh (solid silhouette tint)
    ClipRRect = 3,  // 1:1 port of ClipRRectShader.fsh (SDF rounded-rect clip)
};

struct ColorRGBA {
    float r = 1.0f;
    float g = 1.0f;
    float b = 1.0f;
    float a = 1.0f;

    static constexpr ColorRGBA White() { return {1.0f, 1.0f, 1.0f, 1.0f}; }
    static constexpr ColorRGBA FromU32(uint32_t rgba) {
        return {
            static_cast<float>((rgba >> 24) & 0xFF) / 255.0f,
            static_cast<float>((rgba >> 16) & 0xFF) / 255.0f,
            static_cast<float>((rgba >> 8) & 0xFF) / 255.0f,
            static_cast<float>(rgba & 0xFF) / 255.0f,
        };
    }
};

struct ViewportTransform {
    int surfaceWidth = 1920;
    int surfaceHeight = 1080;
    float viewportX = 0.0f;
    float viewportY = 0.0f;
    float viewportW = 1920.0f;
    float viewportH = 1080.0f;
    float scale = 1.0f;

    void Update(int width, int height) {
        surfaceWidth = std::max(1, width);
        surfaceHeight = std::max(1, height);
        const float sx = static_cast<float>(surfaceWidth) / kLogicalWidth;
        const float sy = static_cast<float>(surfaceHeight) / kLogicalHeight;
        scale = std::min(sx, sy);
        viewportW = kLogicalWidth * scale;
        viewportH = kLogicalHeight * scale;
        viewportX = (static_cast<float>(surfaceWidth) - viewportW) * 0.5f;
        viewportY = (static_cast<float>(surfaceHeight) - viewportH) * 0.5f;
    }

    // Map physical surface px (origin top-left) -> 1920x1080 logical coordinates
    void SurfaceToLogical(float sx, float sy, float& outX, float& outY) const {
        if (scale <= 0.0001f) {
            outX = 0.0f;
            outY = 0.0f;
            return;
        }
        outX = (sx - viewportX) / scale;
        outY = (sy - viewportY) / scale;
    }

    // Map logical coordinate -> GL framebuffer pixel coordinate (origin bottom-left for gl_FragCoord)
    void LogicalToFragCoord(float lx, float ly, float& outFx, float& outFy) const {
        outFx = viewportX + lx * scale;
        const float topPx = viewportY + ly * scale;
        outFy = static_cast<float>(surfaceHeight) - topPx;
    }
};

struct SpriteDrawCmd {
    TextureHandle texture = kInvalidTexture; // kInvalidTexture => built-in 1x1 white texture
    float x = 0.0f;
    float y = 0.0f;
    float w = 0.0f;
    float h = 0.0f;
    float originX = 0.0f; // normalized [0..1] pivot inside quad
    float originY = 0.0f;
    float rotationRad = 0.0f;
    float u0 = 0.0f;
    float v0 = 0.0f;
    float u1 = 1.0f;
    float v1 = 1.0f;
    ColorRGBA color = ColorRGBA::White();
    float depth = 0.0f; // GameMaker depth: larger draws first (further back), smaller draws on top
    ShaderMode shader = ShaderMode::Normal;
    // Shader extra params:
    // HitEffect: p0 = progress [0..1], p1..p3 = flashColor RGB
    // ClipRRect: p0 = originX (logical), p1 = originY (logical), p2 = sizeW (logical), p3 = sizeH (logical), p4 = radius (logical)
    float param0 = 0.0f;
    float param1 = 0.0f;
    float param2 = 0.0f;
    float param3 = 0.0f;
    float param4 = 0.0f;
};

struct GpuCapabilities {
    std::string vendor;
    std::string renderer;
    std::string version;
    int esMajor = 0;
    int esMinor = 0;
    int maxTextureSize = 2048;
    int maxTextureUnits = 8;
    bool astcLdrSupported = false;
    bool pboSupported = true;
};

class IRenderBackend {
public:
    virtual ~IRenderBackend() = default;

    virtual void BeginFrame(float clearR, float clearG, float clearB, float clearA) = 0;
    virtual void Submit(const SpriteDrawCmd& cmd) = 0;
    virtual void EndFrame() = 0;

    virtual TextureHandle CreateTextureRGBA8(int width, int height, const uint8_t* pixels, bool linearFilter = true) = 0;
    virtual void UpdateTextureRGBA8(TextureHandle handle, int width, int height, const uint8_t* pixels) = 0;
    virtual void DestroyTexture(TextureHandle handle) = 0;

    virtual const ViewportTransform& GetViewport() const = 0;
    virtual const GpuCapabilities& GetCapabilities() const = 0;
    virtual uint32_t GetLastFrameDrawCalls() const = 0;
    virtual uint32_t GetLastFrameQuadCount() const = 0;
};

} // namespace fvm
