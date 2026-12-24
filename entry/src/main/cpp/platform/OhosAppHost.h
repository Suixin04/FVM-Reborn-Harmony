#pragma once

#include "engine/AssetPack.h"
#include "engine/AudioAssetManager.h"
#include "engine/AudioMixer.h"
#include "engine/RenderBackend.h"
#include "engine/SpriteAtlasManager.h"
#include "engine/TextAtlasCache.h"
#include "engine/UnifiedInput.h"
#include "game/rooms/FvmGameApp.h"
#include "platform/GlesRenderer.h"
#include "platform/OhosAudioOutput.h"
#include "platform/OhosGamePerformance.h"
#include "platform/OhosPlatformServices.h"
#include "platform/OhosTextRasterizer.h"

#include <ace/xcomponent/native_interface_xcomponent.h>
#include <atomic>
#include <cstdint>
#include <memory>
#include <mutex>
#include <native_display_soloist/native_display_soloist.h>
#include <rawfile/raw_file_manager.h>
#include <string>
#include <vector>

namespace fvm {

struct RuntimeStatsSnapshot {
    double fps = 0.0;
    uint64_t logicTicks = 0;
    uint32_t drawCalls = 0;
    uint32_t quads = 0;
    uint64_t vramBytes = 0;
    uint64_t asyncDecodedPages = 0;
    GpuCapabilities gpuCaps{};
    bool audioActive = false;
    bool gamePerfActive = false;
    int surfaceWidth = 0;
    int surfaceHeight = 0;
};

class OhosAppHost {
public:
    static OhosAppHost& Instance();

    void AttachXComponent(OH_NativeXComponent* xComponent);
    bool InitPlatform(NativeResourceManager* resMgr,
                      const std::string& filesDir,
                      const std::string& cacheDir,
                      const std::string& deviceType);

    void OnLifecycle(const std::string& state);
    void OnDisplayMetrics(int widthPx, int heightPx, float density, int foldStatus, int foldMode);
    void SetPaused(bool paused);
    void PlayTestSfx(float freqHz);
    RuntimeStatsSnapshot GetStats();

    // Thread-safe PC save import/export bridge (called from ArkTS NAPI thread).
    bool ImportSaveJson(const std::string& json);
    std::string ExportPcV19SaveJson();
    std::string PollPendingSavePickerAction();

    // Event push bridge (first_frame / import / export) and system Back interception.
    void SetNativeEventCallback(std::function<void(const std::string&)> cb);
    bool OnBackPress();

private:
    OhosAppHost();
    ~OhosAppHost();

    static void OnSurfaceCreatedCB(OH_NativeXComponent* component, void* window);
    static void OnSurfaceChangedCB(OH_NativeXComponent* component, void* window);
    static void OnSurfaceDestroyedCB(OH_NativeXComponent* component, void* window);
    static void OnDispatchTouchCB(OH_NativeXComponent* component, void* window);
    static void OnDispatchMouseCB(OH_NativeXComponent* component, void* window);
    static void OnDispatchHoverCB(OH_NativeXComponent* component, bool isHover);
    static void OnDispatchAxisCB(OH_NativeXComponent* component, ArkUI_UIInputEvent* event, ArkUI_UIInputEvent_Type type);
    static void OnDispatchKeyCB(OH_NativeXComponent* component, void* window);
    static void OnSoloistFrameCB(long long timestampNs, long long targetTimestampNs, void* data);

    void HandleSurfaceCreated(OH_NativeXComponent* component, void* window);
    void HandleSurfaceChanged(OH_NativeXComponent* component, void* window);
    void HandleSurfaceDestroyed();
    void StepAndRenderFrame(long long timestampNs);
    void ProcessInputEvents();
    void InitGameAppOnRenderThread();
    void ApplyExpectedFrameRate(int32_t minFps, int32_t maxFps, int32_t expectedFps);
    int DesiredTargetFps() const;
    void ApplyConfiguredFrameRate();
    void PushNativeEvent(const std::string& event);
    void NotifyFirstFrameRendered();

    OH_NativeXComponent* xComponent_ = nullptr;
    OH_NativeXComponent_Callback xcCallback_{};
    OH_NativeXComponent_MouseEvent_Callback mouseCallback_{};
    OH_DisplaySoloist* soloist_ = nullptr;
    bool soloistRunning_ = false;

    std::mutex nativeEventMutex_;
    std::function<void(const std::string&)> nativeEventCb_;
    std::atomic<bool> firstFrameRendered_{false};
    bool firstFrameEventDelivered_ = false;

    std::atomic<bool> canConsumeBack_{false};
    std::atomic<bool> backPressPending_{false};

    NativeResourceManager* resMgr_ = nullptr;
    std::string filesDir_;
    std::string cacheDir_;
    std::string deviceType_ = "unknown";

    std::mutex surfaceMutex_;
    void* pendingWindow_ = nullptr;
    int pendingWidth_ = 1920;
    int pendingHeight_ = 1080;
    bool needInitGl_ = false;
    bool needResizeGl_ = false;
    std::atomic<bool> surfaceAlive_{false};
    std::atomic<bool> inForeground_{true};
    std::atomic<bool> paused_{false};
    std::atomic<bool> lowMemoryPending_{false};

    int foldStatus_ = 0;
    int foldMode_ = 0;
    float displayDensity_ = 2.0f;

    GlesRenderer renderer_;
    OhosTextRasterizer textRasterizer_;
    AudioMixer audioMixer_;
    OhosAudioOutput audioOutput_;
    OhosGamePerformance gamePerf_;
    UnifiedInputQueue inputQueue_;
    InputState inputState_{};
    std::vector<RawInputEvent> inputScratch_;

    // Phase 3 full game services (owned & driven on exclusive render thread)
    std::unique_ptr<OhosFileSystem> fileSystem_;
    std::unique_ptr<SpriteAtlasManager> spriteAtlas_;
    std::unique_ptr<AudioAssetManager> audioAssets_;
    std::unique_ptr<TextAtlasCache> textCache_;
    std::unique_ptr<FvmGameApp> gameApp_;

    // Cross-thread save import/export bridge state (ArkTS NAPI thread <-> render thread)
    std::mutex saveBridgeMutex_;
    std::string pendingImportSaveJson_;
    bool hasPendingImportSave_ = false;
    std::string latestV19SaveJson_;
    uint64_t lastExportedSaveRev_ = 0;
    std::string pendingSavePickerAction_;

    long long lastFrameTsNs_ = 0;
    double accumulatorSec_ = 0.0;
    uint64_t logicTicks_ = 0;
    uint32_t fpsFrameCounter_ = 0;
    long long fpsWindowStartNs_ = 0;
    double currentFps_ = 0.0;
    int lastReportedRoom_ = -1;

    std::mutex statsMutex_;
    RuntimeStatsSnapshot statsSnapshot_{};
};

} // namespace fvm
