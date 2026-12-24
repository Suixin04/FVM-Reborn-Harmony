#include "platform/GlesRenderer.h"
#include "platform/OhosLog.h"

#include <EGL/eglext.h>
#include <algorithm>
#include <cmath>
#include <cstring>

namespace fvm {

namespace {

constexpr const char* kSpriteVS = R"GLSL(#version 300 es
precision highp float;

layout(location = 0) in vec2 aCorner;      // [0..1] x [0..1]
layout(location = 1) in vec4 iPosSize;     // x, y, w, h (logical)
layout(location = 2) in vec4 iOriginRot;   // originX, originY, cosR, sinR
layout(location = 3) in vec4 iUvRect;      // u0, v0, u1, v1
layout(location = 4) in vec4 iColor;       // r, g, b, a
layout(location = 5) in vec4 iExtra0;
layout(location = 6) in vec2 iExtra1;

uniform vec2 uLogicalSize;

out vec2 vTexcoord;
out vec4 vColor;
out vec4 vExtra0;
out vec2 vExtra1;
flat out int vTexSlot;

void main() {
    vec2 local = (aCorner - iOriginRot.xy) * iPosSize.zw;
    vec2 rotated = vec2(
        local.x * iOriginRot.z - local.y * iOriginRot.w,
        local.x * iOriginRot.w + local.y * iOriginRot.z
    );
    vec2 logicalPos = iPosSize.xy + rotated;
    vec2 ndc = vec2(
        (logicalPos.x / uLogicalSize.x) * 2.0 - 1.0,
        1.0 - (logicalPos.y / uLogicalSize.y) * 2.0
    );
    gl_Position = vec4(ndc, 0.0, 1.0);
    vTexcoord = mix(iUvRect.xy, iUvRect.zw, aCorner);
    vColor = iColor;
    vExtra0 = iExtra0;
    vExtra1 = iExtra1;
    vTexSlot = int(iExtra1.y + 0.5);
}
)GLSL";

constexpr const char* kNormalFS = R"GLSL(#version 300 es
precision mediump float;

uniform sampler2D uTex0;
uniform sampler2D uTex1;
uniform sampler2D uTex2;
uniform sampler2D uTex3;
uniform sampler2D uTex4;
uniform sampler2D uTex5;
uniform sampler2D uTex6;
uniform sampler2D uTex7;
in vec2 vTexcoord;
in vec4 vColor;
flat in int vTexSlot;
out vec4 fragColor;

vec4 sampleBatchTex(int slot, vec2 uv) {
    if (slot < 4) {
        if (slot < 2) {
            return (slot == 0) ? texture(uTex0, uv) : texture(uTex1, uv);
        } else {
            return (slot == 2) ? texture(uTex2, uv) : texture(uTex3, uv);
        }
    } else {
        if (slot < 6) {
            return (slot == 4) ? texture(uTex4, uv) : texture(uTex5, uv);
        } else {
            return (slot == 6) ? texture(uTex6, uv) : texture(uTex7, uv);
        }
    }
}

void main() {
    vec4 tex = sampleBatchTex(vTexSlot, vTexcoord);
    vec4 outC = tex * vColor;
    if (outC.a < 0.004) discard;
    fragColor = outC;
}
)GLSL";

// 1:1 port of FVM-Reborn shaders/hit_effect/hit_effect.fsh
constexpr const char* kHitEffectFS = R"GLSL(#version 300 es
precision mediump float;

uniform sampler2D uTex0;
uniform sampler2D uTex1;
uniform sampler2D uTex2;
uniform sampler2D uTex3;
uniform sampler2D uTex4;
uniform sampler2D uTex5;
uniform sampler2D uTex6;
uniform sampler2D uTex7;
in vec2 vTexcoord;
in vec4 vColor;
in vec4 vExtra0; // x = u_progress [0..1], yzw = u_flashColor RGB
flat in int vTexSlot;
out vec4 fragColor;

vec4 sampleBatchTex(int slot, vec2 uv) {
    if (slot < 4) {
        if (slot < 2) {
            return (slot == 0) ? texture(uTex0, uv) : texture(uTex1, uv);
        } else {
            return (slot == 2) ? texture(uTex2, uv) : texture(uTex3, uv);
        }
    } else {
        if (slot < 6) {
            return (slot == 4) ? texture(uTex4, uv) : texture(uTex5, uv);
        } else {
            return (slot == 6) ? texture(uTex6, uv) : texture(uTex7, uv);
        }
    }
}

void main() {
    vec4 baseColor = sampleBatchTex(vTexSlot, vTexcoord);
    if (baseColor.a < 0.01) discard;
    baseColor *= vColor;
    float flashIntensity = 1.0 - clamp(vExtra0.x, 0.0, 1.0);
    vec3 finalRgb = baseColor.rgb + vExtra0.yzw * flashIntensity;
    fragColor = vec4(finalRgb, baseColor.a);
}
)GLSL";

// 1:1 port of FVM-Reborn shaders/hit_effect_2/hit_effect_2.fsh
constexpr const char* kHitEffect2FS = R"GLSL(#version 300 es
precision mediump float;

uniform sampler2D uTex0;
uniform sampler2D uTex1;
uniform sampler2D uTex2;
uniform sampler2D uTex3;
uniform sampler2D uTex4;
uniform sampler2D uTex5;
uniform sampler2D uTex6;
uniform sampler2D uTex7;
in vec2 vTexcoord;
in vec4 vColor;
flat in int vTexSlot;
out vec4 fragColor;

vec4 sampleBatchTex(int slot, vec2 uv) {
    if (slot < 4) {
        if (slot < 2) {
            return (slot == 0) ? texture(uTex0, uv) : texture(uTex1, uv);
        } else {
            return (slot == 2) ? texture(uTex2, uv) : texture(uTex3, uv);
        }
    } else {
        if (slot < 6) {
            return (slot == 4) ? texture(uTex4, uv) : texture(uTex5, uv);
        } else {
            return (slot == 6) ? texture(uTex6, uv) : texture(uTex7, uv);
        }
    }
}

void main() {
    vec4 tex = sampleBatchTex(vTexSlot, vTexcoord);
    vec4 outC = vColor * tex;
    if (outC.a < 0.01) discard;
    fragColor = vec4(vColor.rgb, outC.a);
}
)GLSL";

// 1:1 port of FVM-Reborn shaders/ClipRRectShader/ClipRRectShader.fsh
constexpr const char* kClipRRectFS = R"GLSL(#version 300 es
precision highp float;

uniform sampler2D uTex0;
uniform sampler2D uTex1;
uniform sampler2D uTex2;
uniform sampler2D uTex3;
uniform sampler2D uTex4;
uniform sampler2D uTex5;
uniform sampler2D uTex6;
uniform sampler2D uTex7;
in vec2 vTexcoord;
in vec4 vColor;
in vec4 vExtra0; // xy = fragOrigin (bottom-left px), zw = fragSize (px)
in vec2 vExtra1; // x = fragRadius (px)
flat in int vTexSlot;
out vec4 fragColor;

vec4 sampleBatchTex(int slot, vec2 uv) {
    if (slot < 4) {
        if (slot < 2) {
            return (slot == 0) ? texture(uTex0, uv) : texture(uTex1, uv);
        } else {
            return (slot == 2) ? texture(uTex2, uv) : texture(uTex3, uv);
        }
    } else {
        if (slot < 6) {
            return (slot == 4) ? texture(uTex4, uv) : texture(uTex5, uv);
        } else {
            return (slot == 6) ? texture(uTex6, uv) : texture(uTex7, uv);
        }
    }
}

void main() {
    vec2 localPos = gl_FragCoord.xy - vExtra0.xy;
    vec2 halfSize = vExtra0.zw * 0.5;
    vec2 fromCenter = localPos - halfSize;
    float radius = vExtra1.x;
    vec2 q = abs(fromCenter) - (halfSize - vec2(radius));
    float d = length(max(q, 0.0)) + min(max(q.x, q.y), 0.0) - radius;
    float edge = 1.0;
    float alpha = 1.0 - smoothstep(-edge, edge, d);
    if (alpha <= 0.0) discard;
    vec4 tex = sampleBatchTex(vTexSlot, vTexcoord);
    fragColor = vColor * tex * vec4(1.0, 1.0, 1.0, alpha);
}
)GLSL";

constexpr const char* kBatchTexUniformNames[8] = {
    "uTex0", "uTex1", "uTex2", "uTex3", "uTex4", "uTex5", "uTex6", "uTex7",
};

} // namespace

GlesRenderer::~GlesRenderer() {
    Shutdown();
}

bool GlesRenderer::Initialize(void* nativeWindow, int width, int height) {
    Shutdown();
    if (!nativeWindow) {
        FVM_LOGE("GlesRenderer::Initialize failed: null nativeWindow");
        return false;
    }
    if (!InitEgl(nativeWindow)) {
        return false;
    }
    ProbeCapabilities();
    if (!InitPipelines() || !InitBatchBuffers()) {
        Shutdown();
        return false;
    }

    // Create 1x1 solid white fallback texture
    const uint8_t whitePx[4] = {255, 255, 255, 255};
    glGenTextures(1, &whiteTexture_);
    glBindTexture(GL_TEXTURE_2D, whiteTexture_);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, 1, 1, 0, GL_RGBA, GL_UNSIGNED_BYTE, whitePx);

    viewport_.Update(width, height);
    frameQueue_.reserve(1024);
    batchStaging_.reserve(kMaxBatchInstances);
    initialized_ = true;
    FVM_LOGI("GlesRenderer ready: %s | %s | ES %d.%d | maxTex=%d | units=%d | ASTC=%d",
             caps_.renderer.c_str(), caps_.version.c_str(),
             caps_.esMajor, caps_.esMinor, caps_.maxTextureSize, caps_.maxTextureUnits,
             caps_.astcLdrSupported ? 1 : 0);
    return true;
}

bool GlesRenderer::InitEgl(void* nativeWindow) {
    display_ = eglGetDisplay(EGL_DEFAULT_DISPLAY);
    if (display_ == EGL_NO_DISPLAY) {
        FVM_LOGE("eglGetDisplay failed");
        return false;
    }
    EGLint major = 0, minor = 0;
    if (!eglInitialize(display_, &major, &minor)) {
        FVM_LOGE("eglInitialize failed: 0x%x", eglGetError());
        return false;
    }

    const EGLint configAttribs[] = {
        EGL_SURFACE_TYPE, EGL_WINDOW_BIT,
        EGL_RENDERABLE_TYPE, EGL_OPENGL_ES3_BIT,
        EGL_RED_SIZE, 8,
        EGL_GREEN_SIZE, 8,
        EGL_BLUE_SIZE, 8,
        EGL_ALPHA_SIZE, 8,
        EGL_DEPTH_SIZE, 0,
        EGL_STENCIL_SIZE, 0,
        EGL_NONE
    };
    EGLint numConfigs = 0;
    if (!eglChooseConfig(display_, configAttribs, &config_, 1, &numConfigs) || numConfigs == 0) {
        FVM_LOGE("eglChooseConfig failed: 0x%x", eglGetError());
        return false;
    }

    surface_ = eglCreateWindowSurface(display_, config_, reinterpret_cast<EGLNativeWindowType>(nativeWindow), nullptr);
    if (surface_ == EGL_NO_SURFACE) {
        FVM_LOGE("eglCreateWindowSurface failed: 0x%x", eglGetError());
        return false;
    }

    // Prefer OpenGL ES 3.2 on real HarmonyOS devices, smooth automatic fallback to ES 3.0 on emulators
    const EGLint ctxAttribs32[] = {
        EGL_CONTEXT_MAJOR_VERSION, 3,
        EGL_CONTEXT_MINOR_VERSION, 2,
        EGL_NONE
    };
    context_ = eglCreateContext(display_, config_, EGL_NO_CONTEXT, ctxAttribs32);
    if (context_ == EGL_NO_CONTEXT) {
        FVM_LOGI("ES 3.2 context unavailable (emulator/driver), falling back to ES 3.0");
        const EGLint ctxAttribs30[] = {
            EGL_CONTEXT_MAJOR_VERSION, 3,
            EGL_CONTEXT_MINOR_VERSION, 0,
            EGL_NONE
        };
        context_ = eglCreateContext(display_, config_, EGL_NO_CONTEXT, ctxAttribs30);
    }
    if (context_ == EGL_NO_CONTEXT) {
        FVM_LOGE("eglCreateContext failed: 0x%x", eglGetError());
        return false;
    }

    if (!eglMakeCurrent(display_, surface_, surface_, context_)) {
        FVM_LOGE("eglMakeCurrent failed: 0x%x", eglGetError());
        return false;
    }
    // Let DisplaySoloist pace frame submission without double-blocking swap
    eglSwapInterval(display_, 0);
    return true;
}

void GlesRenderer::ProbeCapabilities() {
    auto safeStr = [](const GLubyte* s) -> std::string {
        return s ? reinterpret_cast<const char*>(s) : "unknown";
    };
    caps_.vendor = safeStr(glGetString(GL_VENDOR));
    caps_.renderer = safeStr(glGetString(GL_RENDERER));
    caps_.version = safeStr(glGetString(GL_VERSION));

    GLint maj = 3, min = 0;
    glGetIntegerv(GL_MAJOR_VERSION, &maj);
    glGetIntegerv(GL_MINOR_VERSION, &min);
    caps_.esMajor = maj;
    caps_.esMinor = min;

    glGetIntegerv(GL_MAX_TEXTURE_SIZE, &caps_.maxTextureSize);
    glGetIntegerv(GL_MAX_TEXTURE_IMAGE_UNITS, &caps_.maxTextureUnits);

    caps_.astcLdrSupported = false;
    GLint numExt = 0;
    glGetIntegerv(GL_NUM_EXTENSIONS, &numExt);
    for (GLint i = 0; i < numExt; ++i) {
        const char* ext = reinterpret_cast<const char*>(glGetStringi(GL_EXTENSIONS, static_cast<GLuint>(i)));
        if (ext && std::strcmp(ext, "GL_KHR_texture_compression_astc_ldr") == 0) {
            caps_.astcLdrSupported = true;
            break;
        }
    }
}

GLuint GlesRenderer::CompileShader(GLenum type, const char* src) {
    GLuint sh = glCreateShader(type);
    glShaderSource(sh, 1, &src, nullptr);
    glCompileShader(sh);
    GLint ok = 0;
    glGetShaderiv(sh, GL_COMPILE_STATUS, &ok);
    if (!ok) {
        char logBuf[512] = {0};
        glGetShaderInfoLog(sh, sizeof(logBuf) - 1, nullptr, logBuf);
        FVM_LOGE("Shader compile error (type=0x%x): %s", type, logBuf);
        glDeleteShader(sh);
        return 0;
    }
    return sh;
}

GLuint GlesRenderer::LinkProgram(const char* vsSrc, const char* fsSrc) {
    GLuint vs = CompileShader(GL_VERTEX_SHADER, vsSrc);
    GLuint fs = CompileShader(GL_FRAGMENT_SHADER, fsSrc);
    if (!vs || !fs) {
        if (vs) glDeleteShader(vs);
        if (fs) glDeleteShader(fs);
        return 0;
    }
    GLuint prog = glCreateProgram();
    glAttachShader(prog, vs);
    glAttachShader(prog, fs);
    glLinkProgram(prog);
    glDeleteShader(vs);
    glDeleteShader(fs);

    GLint ok = 0;
    glGetProgramiv(prog, GL_LINK_STATUS, &ok);
    if (!ok) {
        char logBuf[512] = {0};
        glGetProgramInfoLog(prog, sizeof(logBuf) - 1, nullptr, logBuf);
        FVM_LOGE("Program link error: %s", logBuf);
        glDeleteProgram(prog);
        return 0;
    }
    return prog;
}

bool GlesRenderer::InitPipelines() {
    const char* fragSources[4] = {
        kNormalFS,
        kHitEffectFS,
        kHitEffect2FS,
        kClipRRectFS,
    };
    for (size_t i = 0; i < 4; ++i) {
        programs_[i] = LinkProgram(kSpriteVS, fragSources[i]);
        if (!programs_[i]) {
            return false;
        }
        uLogicalSizeLoc_[i] = glGetUniformLocation(programs_[i], "uLogicalSize");
        glUseProgram(programs_[i]);
        for (size_t s = 0; s < 8; ++s) {
            uTexLoc_[i][s] = glGetUniformLocation(programs_[i], kBatchTexUniformNames[s]);
            if (uTexLoc_[i][s] >= 0) {
                glUniform1i(uTexLoc_[i][s], static_cast<GLint>(s));
            }
        }
    }
    glUseProgram(0);
    return true;
}

bool GlesRenderer::InitBatchBuffers() {
    glGenVertexArrays(1, &vao_);
    glBindVertexArray(vao_);

    const float corners[8] = {
        0.0f, 0.0f,
        1.0f, 0.0f,
        1.0f, 1.0f,
        0.0f, 1.0f,
    };
    const uint16_t indices[6] = {0, 1, 2, 0, 2, 3};

    glGenBuffers(1, &quadVbo_);
    glBindBuffer(GL_ARRAY_BUFFER, quadVbo_);
    glBufferData(GL_ARRAY_BUFFER, sizeof(corners), corners, GL_STATIC_DRAW);
    glEnableVertexAttribArray(0);
    glVertexAttribPointer(0, 2, GL_FLOAT, GL_FALSE, 2 * sizeof(float), nullptr);

    glGenBuffers(1, &quadEbo_);
    glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, quadEbo_);
    glBufferData(GL_ELEMENT_ARRAY_BUFFER, sizeof(indices), indices, GL_STATIC_DRAW);

    glGenBuffers(1, &instanceVbo_);
    glBindBuffer(GL_ARRAY_BUFFER, instanceVbo_);
    glBufferData(GL_ARRAY_BUFFER, kMaxBatchInstances * sizeof(InstanceVertex), nullptr, GL_STREAM_DRAW);

    const GLsizei stride = static_cast<GLsizei>(sizeof(InstanceVertex));
    auto bindInst = [&](GLuint loc, GLint comps, size_t offset) {
        glEnableVertexAttribArray(loc);
        glVertexAttribPointer(loc, comps, GL_FLOAT, GL_FALSE, stride, reinterpret_cast<const void*>(offset));
        glVertexAttribDivisor(loc, 1);
    };
    bindInst(1, 4, offsetof(InstanceVertex, posSize));
    bindInst(2, 4, offsetof(InstanceVertex, originRot));
    bindInst(3, 4, offsetof(InstanceVertex, uvRect));
    bindInst(4, 4, offsetof(InstanceVertex, color));
    bindInst(5, 4, offsetof(InstanceVertex, extra0));
    bindInst(6, 2, offsetof(InstanceVertex, extra1));

    glBindVertexArray(0);
    return true;
}

void GlesRenderer::Resize(int width, int height) {
    viewport_.Update(width, height);
    FVM_LOGI("GlesRenderer::Resize surface=%dx%d viewport=(%.1f,%.1f %.1fx%.1f scale=%.3f)",
             width, height, viewport_.viewportX, viewport_.viewportY,
             viewport_.viewportW, viewport_.viewportH, viewport_.scale);
}

void GlesRenderer::Shutdown() {
    if (display_ != EGL_NO_DISPLAY && context_ != EGL_NO_CONTEXT) {
        eglMakeCurrent(display_, surface_, surface_, context_);
        for (auto& kv : textures_) {
            if (kv.second) glDeleteTextures(1, &kv.second);
        }
        textures_.clear();
        if (whiteTexture_) { glDeleteTextures(1, &whiteTexture_); whiteTexture_ = 0; }
        for (auto& p : programs_) {
            if (p) { glDeleteProgram(p); p = 0; }
        }
        if (instanceVbo_) { glDeleteBuffers(1, &instanceVbo_); instanceVbo_ = 0; }
        if (quadEbo_) { glDeleteBuffers(1, &quadEbo_); quadEbo_ = 0; }
        if (quadVbo_) { glDeleteBuffers(1, &quadVbo_); quadVbo_ = 0; }
        if (vao_) { glDeleteVertexArrays(1, &vao_); vao_ = 0; }

        eglMakeCurrent(display_, EGL_NO_SURFACE, EGL_NO_SURFACE, EGL_NO_CONTEXT);
    }
    if (context_ != EGL_NO_CONTEXT) {
        eglDestroyContext(display_, context_);
        context_ = EGL_NO_CONTEXT;
    }
    if (surface_ != EGL_NO_SURFACE) {
        eglDestroySurface(display_, surface_);
        surface_ = EGL_NO_SURFACE;
    }
    if (display_ != EGL_NO_DISPLAY) {
        eglTerminate(display_);
        display_ = EGL_NO_DISPLAY;
    }
    initialized_ = false;
}

void GlesRenderer::BeginFrame(float clearR, float clearG, float clearB, float clearA) {
    if (!initialized_) return;
    frameQueue_.clear();

    // Clear full physical surface: warm obsidian letterbox bars on non-16:9 screens, pure black otherwise
    glDisable(GL_SCISSOR_TEST);
    glViewport(0, 0, viewport_.surfaceWidth, viewport_.surfaceHeight);
    if (viewport_.viewportX > 2.0f || viewport_.viewportY > 2.0f) {
        glClearColor(0.045f, 0.038f, 0.034f, 1.0f);
    } else {
        glClearColor(0.0f, 0.0f, 0.0f, 1.0f);
    }
    glClear(GL_COLOR_BUFFER_BIT);

    // Restrict game canvas clear & draw to exact 16:9 letterboxed viewport
    const GLint vx = static_cast<GLint>(std::lround(viewport_.viewportX));
    const GLint vyTop = static_cast<GLint>(std::lround(viewport_.viewportY));
    const GLint vw = static_cast<GLint>(std::lround(viewport_.viewportW));
    const GLint vh = static_cast<GLint>(std::lround(viewport_.viewportH));
    const GLint vyGl = viewport_.surfaceHeight - (vyTop + vh);

    glViewport(vx, vyGl, vw, vh);
    glEnable(GL_SCISSOR_TEST);
    glScissor(vx, vyGl, vw, vh);
    glClearColor(clearR, clearG, clearB, clearA);
    glClear(GL_COLOR_BUFFER_BIT);

    glEnable(GL_BLEND);
    glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
    glDisable(GL_DEPTH_TEST);
}

void GlesRenderer::Submit(const SpriteDrawCmd& cmd) {
    if (!initialized_) return;
    frameQueue_.push_back(cmd);
}

void GlesRenderer::FlushBatch(ShaderMode mode, const GLuint* glTextures, size_t texCount,
                              const std::vector<InstanceVertex>& instances) {
    if (instances.empty()) return;
    const size_t idx = static_cast<size_t>(mode);
    glUseProgram(programs_[idx]);
    glUniform2f(uLogicalSizeLoc_[idx], kLogicalWidth, kLogicalHeight);
    // Bind all 8 active sampler2D slots to complete 2D textures so mobile drivers never see an unbound sampler.
    for (size_t s = 0; s < 8; ++s) {
        const GLuint tex = (glTextures != nullptr && s < texCount && glTextures[s] != 0)
                               ? glTextures[s]
                               : whiteTexture_;
        glActiveTexture(static_cast<GLenum>(GL_TEXTURE0 + s));
        glBindTexture(GL_TEXTURE_2D, tex);
        if (uTexLoc_[idx][s] >= 0) {
            glUniform1i(uTexLoc_[idx][s], static_cast<GLint>(s));
        }
    }
    glActiveTexture(GL_TEXTURE0);

    glBindVertexArray(vao_);
    glBindBuffer(GL_ARRAY_BUFFER, instanceVbo_);
    // Upload exact live instance bytes to eliminate full-capacity orphan allocations every flush.
    const GLsizeiptr byteLen = static_cast<GLsizeiptr>(instances.size() * sizeof(InstanceVertex));
    glBufferData(GL_ARRAY_BUFFER, byteLen, instances.data(), GL_STREAM_DRAW);

    glDrawElementsInstanced(GL_TRIANGLES, 6, GL_UNSIGNED_SHORT, nullptr,
                            static_cast<GLsizei>(instances.size()));
    ++lastDrawCalls_;
    lastQuadCount_ += static_cast<uint32_t>(instances.size());
}

void GlesRenderer::EndFrame() {
    if (!initialized_) return;
    lastDrawCalls_ = 0;
    lastQuadCount_ = 0;

    // Stable sort by GameMaker depth descending (higher depth = background, drawn first)
    std::stable_sort(frameQueue_.begin(), frameQueue_.end(),
                     [](const SpriteDrawCmd& a, const SpriteDrawCmd& b) {
                         return a.depth > b.depth;
                     });

    batchStaging_.clear();
    ShaderMode activeMode = ShaderMode::Normal;
    GLuint activeTextures[8] = {0, 0, 0, 0, 0, 0, 0, 0};
    size_t activeTexCount = 0;
    const size_t maxSlots = static_cast<size_t>(std::clamp(caps_.maxTextureUnits, 1, 8));

    auto flushActive = [&]() {
        if (!batchStaging_.empty()) {
            FlushBatch(activeMode, activeTextures, activeTexCount, batchStaging_);
            batchStaging_.clear();
        }
        activeTexCount = 0;
    };

    for (const auto& cmd : frameQueue_) {
        GLuint tex = whiteTexture_;
        if (cmd.texture != kInvalidTexture) {
            auto it = textures_.find(cmd.texture);
            if (it != textures_.end()) {
                tex = it->second;
            }
        }
        if (cmd.shader != activeMode || batchStaging_.size() >= kMaxBatchInstances) {
            flushActive();
            activeMode = cmd.shader;
        }

        size_t slotIdx = 0;
        bool foundSlot = false;
        for (size_t s = 0; s < activeTexCount; ++s) {
            if (activeTextures[s] == tex) {
                slotIdx = s;
                foundSlot = true;
                break;
            }
        }
        if (!foundSlot) {
            if (activeTexCount >= maxSlots) {
                flushActive();
            }
            slotIdx = activeTexCount;
            activeTextures[slotIdx] = tex;
            ++activeTexCount;
        }

        InstanceVertex inst{};
        inst.posSize[0] = cmd.x;
        inst.posSize[1] = cmd.y;
        inst.posSize[2] = cmd.w;
        inst.posSize[3] = cmd.h;
        inst.originRot[0] = cmd.originX;
        inst.originRot[1] = cmd.originY;
        if (cmd.rotationRad == 0.0f) {
            inst.originRot[2] = 1.0f;
            inst.originRot[3] = 0.0f;
        } else {
            inst.originRot[2] = std::cos(cmd.rotationRad);
            inst.originRot[3] = std::sin(cmd.rotationRad);
        }
        inst.uvRect[0] = cmd.u0;
        inst.uvRect[1] = cmd.v0;
        inst.uvRect[2] = cmd.u1;
        inst.uvRect[3] = cmd.v1;
        inst.color[0] = cmd.color.r;
        inst.color[1] = cmd.color.g;
        inst.color[2] = cmd.color.b;
        inst.color[3] = cmd.color.a;

        if (cmd.shader == ShaderMode::ClipRRect) {
            // Convert logical rect (top-left origin) into GL bottom-left gl_FragCoord pixel space
            float fx = 0.0f, fyTop = 0.0f;
            viewport_.LogicalToFragCoord(cmd.param0, cmd.param1, fx, fyTop);
            const float fw = cmd.param2 * viewport_.scale;
            const float fh = cmd.param3 * viewport_.scale;
            inst.extra0[0] = fx;
            inst.extra0[1] = fyTop - fh;
            inst.extra0[2] = fw;
            inst.extra0[3] = fh;
            inst.extra1[0] = cmd.param4 * viewport_.scale;
            inst.extra1[1] = static_cast<float>(slotIdx);
        } else {
            inst.extra0[0] = cmd.param0;
            inst.extra0[1] = cmd.param1;
            inst.extra0[2] = cmd.param2;
            inst.extra0[3] = cmd.param3;
            inst.extra1[0] = cmd.param4;
            inst.extra1[1] = static_cast<float>(slotIdx);
        }
        batchStaging_.push_back(inst);
    }

    if (!batchStaging_.empty()) {
        FlushBatch(activeMode, activeTextures, activeTexCount, batchStaging_);
    }

    glDisable(GL_SCISSOR_TEST);
    eglSwapBuffers(display_, surface_);
}

TextureHandle GlesRenderer::CreateTextureRGBA8(int width, int height, const uint8_t* pixels, bool linearFilter) {
    if (!initialized_ || width <= 0 || height <= 0) return kInvalidTexture;
    GLuint tex = 0;
    glGenTextures(1, &tex);
    glBindTexture(GL_TEXTURE_2D, tex);
    const GLint filter = linearFilter ? GL_LINEAR : GL_NEAREST;
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, filter);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, filter);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    glPixelStorei(GL_UNPACK_ALIGNMENT, 1);
    glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, width, height, 0, GL_RGBA, GL_UNSIGNED_BYTE, pixels);
    const TextureHandle handle = nextTexHandle_++;
    textures_[handle] = tex;
    return handle;
}

void GlesRenderer::UpdateTextureRGBA8(TextureHandle handle, int width, int height, const uint8_t* pixels) {
    if (!initialized_ || !pixels || width <= 0 || height <= 0) return;
    auto it = textures_.find(handle);
    if (it == textures_.end()) return;
    glBindTexture(GL_TEXTURE_2D, it->second);
    glPixelStorei(GL_UNPACK_ALIGNMENT, 1);
    glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, width, height, 0, GL_RGBA, GL_UNSIGNED_BYTE, pixels);
}

void GlesRenderer::DestroyTexture(TextureHandle handle) {
    auto it = textures_.find(handle);
    if (it == textures_.end()) return;
    if (it->second) {
        glDeleteTextures(1, &it->second);
    }
    textures_.erase(it);
}

} // namespace fvm
