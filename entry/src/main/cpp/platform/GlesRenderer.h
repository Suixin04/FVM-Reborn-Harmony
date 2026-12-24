#pragma once

#include "engine/RenderBackend.h"

#include <EGL/egl.h>
#include <GLES3/gl3.h>
#include <array>
#include <unordered_map>
#include <vector>

namespace fvm {

class GlesRenderer final : public IRenderBackend {
public:
    GlesRenderer() = default;
    ~GlesRenderer() override;

    bool Initialize(void* nativeWindow, int width, int height);
    void Resize(int width, int height);
    void Shutdown();
    bool IsReady() const { return initialized_; }

    void BeginFrame(float clearR, float clearG, float clearB, float clearA) override;
    void Submit(const SpriteDrawCmd& cmd) override;
    void EndFrame() override;

    TextureHandle CreateTextureRGBA8(int width, int height, const uint8_t* pixels, bool linearFilter = true) override;
    void UpdateTextureRGBA8(TextureHandle handle, int width, int height, const uint8_t* pixels) override;
    void DestroyTexture(TextureHandle handle) override;

    const ViewportTransform& GetViewport() const override { return viewport_; }
    const GpuCapabilities& GetCapabilities() const override { return caps_; }
    uint32_t GetLastFrameDrawCalls() const override { return lastDrawCalls_; }
    uint32_t GetLastFrameQuadCount() const override { return lastQuadCount_; }

private:
    struct InstanceVertex {
        float posSize[4];    // x, y, w, h (logical 1920x1080)
        float originRot[4];  // originX, originY, cosR, sinR
        float uvRect[4];     // u0, v0, u1, v1
        float color[4];      // r, g, b, a
        float extra0[4];     // hit: (progress, flashR, flashG, flashB) | clip: (fragOriginX, fragOriginY, fragSizeW, fragSizeH)
        float extra1[2];     // x: clip radius (px) | y: batch texture slot 0..7
    };

    bool InitEgl(void* nativeWindow);
    void ProbeCapabilities();
    bool InitPipelines();
    bool InitBatchBuffers();
    GLuint CompileShader(GLenum type, const char* src);
    GLuint LinkProgram(const char* vsSrc, const char* fsSrc);
    void FlushBatch(ShaderMode mode, const GLuint* glTextures, size_t texCount,
                    const std::vector<InstanceVertex>& instances);

    bool initialized_ = false;
    EGLDisplay display_ = EGL_NO_DISPLAY;
    EGLSurface surface_ = EGL_NO_SURFACE;
    EGLContext context_ = EGL_NO_CONTEXT;
    EGLConfig config_ = nullptr;

    ViewportTransform viewport_{};
    GpuCapabilities caps_{};

    std::array<GLuint, 4> programs_{0, 0, 0, 0};
    std::array<GLint, 4> uLogicalSizeLoc_{-1, -1, -1, -1};
    std::array<std::array<GLint, 8>, 4> uTexLoc_{};

    GLuint vao_ = 0;
    GLuint quadVbo_ = 0;
    GLuint quadEbo_ = 0;
    GLuint instanceVbo_ = 0;
    GLuint whiteTexture_ = 0;

    static constexpr size_t kMaxBatchInstances = 4096;
    std::vector<SpriteDrawCmd> frameQueue_;
    std::vector<InstanceVertex> batchStaging_;

    TextureHandle nextTexHandle_ = 1;
    std::unordered_map<TextureHandle, GLuint> textures_;

    uint32_t lastDrawCalls_ = 0;
    uint32_t lastQuadCount_ = 0;
};

} // namespace fvm
