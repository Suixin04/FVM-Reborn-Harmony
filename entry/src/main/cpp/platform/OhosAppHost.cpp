#include "platform/OhosAppHost.h"
#include "game/core/SaveManager.h"
#include "platform/OhosLog.h"

#include <algorithm>
#include <arkui/ui_input_event.h>
#include <cmath>
#include <cstdio>
#include <fstream>

namespace fvm {

OhosAppHost& OhosAppHost::Instance() {
    static OhosAppHost instance;
    return instance;
}

OhosAppHost::OhosAppHost() : audioOutput_(&audioMixer_) {}

OhosAppHost::~OhosAppHost() {
    HandleSurfaceDestroyed();
    audioOutput_.Stop();
    gamePerf_.Shutdown();
    if (resMgr_) {
        OH_ResourceManager_ReleaseNativeResourceManager(resMgr_);
        resMgr_ = nullptr;
    }
}

void OhosAppHost::AttachXComponent(OH_NativeXComponent* xComponent) {
    if (!xComponent) return;
    xComponent_ = xComponent;

    xcCallback_.OnSurfaceCreated = &OhosAppHost::OnSurfaceCreatedCB;
    xcCallback_.OnSurfaceChanged = &OhosAppHost::OnSurfaceChangedCB;
    xcCallback_.OnSurfaceDestroyed = &OhosAppHost::OnSurfaceDestroyedCB;
    xcCallback_.DispatchTouchEvent = &OhosAppHost::OnDispatchTouchCB;
    OH_NativeXComponent_RegisterCallback(xComponent_, &xcCallback_);

    mouseCallback_.DispatchMouseEvent = &OhosAppHost::OnDispatchMouseCB;
    mouseCallback_.DispatchHoverEvent = &OhosAppHost::OnDispatchHoverCB;
    OH_NativeXComponent_RegisterMouseEventCallback(xComponent_, &mouseCallback_);

    OH_NativeXComponent_RegisterUIInputEventCallback(
        xComponent_, &OhosAppHost::OnDispatchAxisCB, ARKUI_UIINPUTEVENT_TYPE_AXIS);
    OH_NativeXComponent_RegisterKeyEventCallback(xComponent_, &OhosAppHost::OnDispatchKeyCB);

    OH_NativeXComponent_SetNeedSoftKeyboard(xComponent_, false);

    ApplyConfiguredFrameRate();

    FVM_LOGI("Attached OH_NativeXComponent with Touch/Mouse/Hover/Axis/Key callbacks (adaptive 60/120Hz)");
}

void OhosAppHost::ApplyExpectedFrameRate(int32_t minFps, int32_t maxFps, int32_t expectedFps) {
    if (xComponent_) {
        OH_NativeXComponent_ExpectedRateRange range{minFps, maxFps, expectedFps};
        OH_NativeXComponent_SetExpectedFrameRateRange(xComponent_, &range);
    }
    if (soloist_) {
        DisplaySoloist_ExpectedRateRange range{minFps, maxFps, expectedFps};
        OH_DisplaySoloist_SetExpectedFrameRateRange(soloist_, &range);
    }
}

int OhosAppHost::DesiredTargetFps() const {
    if (gameApp_ && !gameApp_->IsHighFpsInterpEnabled()) {
        return 60;
    }
    return 120;
}

void OhosAppHost::ApplyConfiguredFrameRate() {
    const int targetFps = DesiredTargetFps();
    ApplyExpectedFrameRate(60, targetFps, targetFps);
}

void OhosAppHost::PushNativeEvent(const std::string& event) {
    std::function<void(const std::string&)> cb;
    {
        std::lock_guard<std::mutex> lock(nativeEventMutex_);
        cb = nativeEventCb_;
    }
    if (cb) {
        cb(event);
    }
}

void OhosAppHost::NotifyFirstFrameRendered() {
    firstFrameRendered_.store(true, std::memory_order_release);
    std::function<void(const std::string&)> cb;
    {
        std::lock_guard<std::mutex> lock(nativeEventMutex_);
        if (!firstFrameEventDelivered_ && nativeEventCb_) {
            firstFrameEventDelivered_ = true;
            cb = nativeEventCb_;
        }
    }
    if (cb) {
        cb("first_frame");
    }
}

void OhosAppHost::SetNativeEventCallback(std::function<void(const std::string&)> cb) {
    std::function<void(const std::string&)> immediate;
    {
        std::lock_guard<std::mutex> lock(nativeEventMutex_);
        nativeEventCb_ = std::move(cb);
        if (nativeEventCb_ && firstFrameRendered_.load(std::memory_order_acquire)) {
            firstFrameEventDelivered_ = true;
            immediate = nativeEventCb_;
        }
    }
    if (immediate) {
        immediate("first_frame");
    }
}

bool OhosAppHost::OnBackPress() {
    if (!canConsumeBack_.load(std::memory_order_acquire)) {
        return false;
    }
    backPressPending_.store(true, std::memory_order_release);
    return true;
}

bool OhosAppHost::InitPlatform(NativeResourceManager* resMgr,
                               const std::string& filesDir,
                               const std::string& cacheDir,
                               const std::string& deviceType) {
    if (resMgr && !resMgr_) {
        resMgr_ = resMgr;
    }
    filesDir_ = filesDir;
    cacheDir_ = cacheDir;
    deviceType_ = deviceType;

    gamePerf_.Initialize("com.suixin.fvm", "3.2.0.0");
    if (!audioOutput_.IsRunning()) {
        audioOutput_.Start();
    }
    FVM_LOGI("InitPlatform device=%s filesDir=%s audio=%d gamePerf=%d",
             deviceType_.c_str(), filesDir_.c_str(),
             audioOutput_.IsRunning() ? 1 : 0,
             gamePerf_.IsActive() ? 1 : 0);
    return true;
}

void OhosAppHost::OnLifecycle(const std::string& state) {
    FVM_LOGI("OnLifecycle: %s", state.c_str());
    if (state == "background") {
        inForeground_.store(false, std::memory_order_relaxed);
        audioOutput_.Pause();
        if (soloist_ && soloistRunning_) {
            OH_DisplaySoloist_Stop(soloist_);
            soloistRunning_ = false;
        }
        if (gameApp_) {
            gameApp_->OnBackground();
        }
    } else if (state == "foreground") {
        inForeground_.store(true, std::memory_order_relaxed);
        audioOutput_.Resume();
        ApplyConfiguredFrameRate();
        const int targetFps = DesiredTargetFps();
        if (soloist_ && surfaceAlive_.load() && !soloistRunning_) {
            DisplaySoloist_ExpectedRateRange range{60, targetFps, targetFps};
            OH_DisplaySoloist_SetExpectedFrameRateRange(soloist_, &range);
            lastFrameTsNs_ = 0;
            OH_DisplaySoloist_Start(soloist_, &OhosAppHost::OnSoloistFrameCB, this);
            soloistRunning_ = true;
            FVM_LOGI("OH_DisplaySoloist restarted on foreground (60/%d/%d)", targetFps, targetFps);
        }
    } else if (state == "window_active") {
        ApplyConfiguredFrameRate();
    } else if (state == "window_inactive") {
        ApplyExpectedFrameRate(30, 60, 30);
    } else if (state.rfind("memory_", 0) == 0) {
        lowMemoryPending_.store(true, std::memory_order_relaxed);
    } else if (state == "destroy") {
        audioOutput_.Stop();
    }
}

void OhosAppHost::OnDisplayMetrics(int widthPx, int heightPx, float density, int foldStatus, int foldMode) {
    displayDensity_ = density > 0.1f ? density : 2.0f;
    foldStatus_ = foldStatus;
    foldMode_ = foldMode;
    FVM_LOGI("OnDisplayMetrics: %dx%d density=%.2f foldStatus=%d foldMode=%d",
             widthPx, heightPx, displayDensity_, foldStatus_, foldMode_);
}

void OhosAppHost::SetPaused(bool paused) {
    paused_.store(paused, std::memory_order_relaxed);
    if (gameApp_) {
        gameApp_->SetPaused(paused);
    }
}

void OhosAppHost::PlayTestSfx(float freqHz) {
    audioMixer_.PlayProceduralChime(freqHz, 0.16f, 0.25f);
}

RuntimeStatsSnapshot OhosAppHost::GetStats() {
    std::lock_guard<std::mutex> lock(statsMutex_);
    return statsSnapshot_;
}

bool OhosAppHost::ImportSaveJson(const std::string& json) {
    SaveData tmp{};
    if (!SaveManager::Deserialize(json, tmp)) {
        return false;
    }
    const std::string v19 = SaveManager::SerializeUpstreamV19(tmp);
    std::lock_guard<std::mutex> lock(saveBridgeMutex_);
    pendingImportSaveJson_ = json;
    hasPendingImportSave_ = true;
    latestV19SaveJson_ = v19;
    return true;
}

std::string OhosAppHost::ExportPcV19SaveJson() {
    std::lock_guard<std::mutex> lock(saveBridgeMutex_);
    if (latestV19SaveJson_.empty() && !filesDir_.empty()) {
        int activeSlot = 1;
        {
            std::ifstream slotFile(filesDir_ + "/saves/active_slot.txt");
            int parsed = 0;
            if (slotFile >> parsed && parsed >= 1 && parsed <= 5) {
                activeSlot = parsed;
            }
        }
        SaveData data{};
        const std::string activePath =
            filesDir_ + "/saves/save" + std::to_string(activeSlot) + ".json";
        bool loaded = SaveManager::LoadFromFile(activePath, data);
        if (!loaded && activeSlot != 1) {
            loaded = SaveManager::LoadFromFile(filesDir_ + "/saves/save1.json", data);
        }
        if (loaded) {
            latestV19SaveJson_ = SaveManager::SerializeUpstreamV19(data);
        }
    }
    return latestV19SaveJson_;
}

std::string OhosAppHost::PollPendingSavePickerAction() {
    std::lock_guard<std::mutex> lock(saveBridgeMutex_);
    std::string action = pendingSavePickerAction_;
    pendingSavePickerAction_.clear();
    return action;
}

void OhosAppHost::OnSurfaceCreatedCB(OH_NativeXComponent* component, void* window) {
    Instance().HandleSurfaceCreated(component, window);
}

void OhosAppHost::OnSurfaceChangedCB(OH_NativeXComponent* component, void* window) {
    Instance().HandleSurfaceChanged(component, window);
}

void OhosAppHost::OnSurfaceDestroyedCB(OH_NativeXComponent* /*component*/, void* /*window*/) {
    Instance().HandleSurfaceDestroyed();
}

void OhosAppHost::HandleSurfaceCreated(OH_NativeXComponent* component, void* window) {
    uint64_t w = 1920, h = 1080;
    OH_NativeXComponent_GetXComponentSize(component, window, &w, &h);
    FVM_LOGI("OnSurfaceCreated: %llux%llu", static_cast<unsigned long long>(w), static_cast<unsigned long long>(h));

    {
        std::lock_guard<std::mutex> lock(surfaceMutex_);
        pendingWindow_ = window;
        pendingWidth_ = static_cast<int>(w);
        pendingHeight_ = static_cast<int>(h);
        needInitGl_ = true;
        needResizeGl_ = false;
    }
    surfaceAlive_.store(true, std::memory_order_release);
    ApplyConfiguredFrameRate();

    if (!soloist_) {
        soloist_ = OH_DisplaySoloist_Create(true);
        if (soloist_) {
            ApplyConfiguredFrameRate();
            if (!soloistRunning_ && inForeground_.load(std::memory_order_relaxed)) {
                lastFrameTsNs_ = 0;
                OH_DisplaySoloist_Start(soloist_, &OhosAppHost::OnSoloistFrameCB, this);
                soloistRunning_ = true;
                FVM_LOGI("OH_DisplaySoloist exclusive render thread started");
            }
        } else {
            FVM_LOGE("OH_DisplaySoloist_Create failed!");
        }
    } else if (!soloistRunning_ && inForeground_.load(std::memory_order_relaxed)) {
        lastFrameTsNs_ = 0;
        OH_DisplaySoloist_Start(soloist_, &OhosAppHost::OnSoloistFrameCB, this);
        soloistRunning_ = true;
        FVM_LOGI("OH_DisplaySoloist restarted on surface recreated");
    }
}

void OhosAppHost::HandleSurfaceChanged(OH_NativeXComponent* component, void* window) {
    uint64_t w = 1920, h = 1080;
    OH_NativeXComponent_GetXComponentSize(component, window, &w, &h);
    FVM_LOGI("OnSurfaceChanged: %llux%llu", static_cast<unsigned long long>(w), static_cast<unsigned long long>(h));
    std::lock_guard<std::mutex> lock(surfaceMutex_);
    pendingWidth_ = static_cast<int>(w);
    pendingHeight_ = static_cast<int>(h);
    needResizeGl_ = true;
}

void OhosAppHost::HandleSurfaceDestroyed() {
    FVM_LOGI("OnSurfaceDestroyed");
    surfaceAlive_.store(false, std::memory_order_release);
    if (soloist_) {
        if (soloistRunning_) {
            OH_DisplaySoloist_Stop(soloist_);
            soloistRunning_ = false;
        }
        OH_DisplaySoloist_Destroy(soloist_);
        soloist_ = nullptr;
    }
    soloistRunning_ = false;
    std::lock_guard<std::mutex> lock(surfaceMutex_);
    pendingWindow_ = nullptr;
    needInitGl_ = false;
    needResizeGl_ = false;
}

void OhosAppHost::OnDispatchTouchCB(OH_NativeXComponent* component, void* window) {
    OH_NativeXComponent_TouchEvent ev{};
    if (OH_NativeXComponent_GetTouchEvent(component, window, &ev) != OH_NATIVEXCOMPONENT_RESULT_SUCCESS) {
        return;
    }
    RawInputEvent out{};
    out.isTouch = true;
    out.button = PointerButton::Left;
    out.pointerId = ev.id;
    out.surfaceX = ev.x;
    out.surfaceY = ev.y;
    switch (ev.type) {
        case OH_NATIVEXCOMPONENT_DOWN: out.kind = InputEventKind::PointerDown; break;
        case OH_NATIVEXCOMPONENT_MOVE: out.kind = InputEventKind::PointerMove; break;
        case OH_NATIVEXCOMPONENT_UP: out.kind = InputEventKind::PointerUp; break;
        default: out.kind = InputEventKind::PointerCancel; break;
    }
    Instance().inputQueue_.Push(out);
}

void OhosAppHost::OnDispatchMouseCB(OH_NativeXComponent* component, void* window) {
    OH_NativeXComponent_MouseEvent ev{};
    if (OH_NativeXComponent_GetMouseEvent(component, window, &ev) != OH_NATIVEXCOMPONENT_RESULT_SUCCESS) {
        return;
    }
    RawInputEvent out{};
    out.isTouch = false;
    out.surfaceX = ev.x;
    out.surfaceY = ev.y;
    if (ev.button == OH_NATIVEXCOMPONENT_RIGHT_BUTTON) {
        out.button = PointerButton::Right;
    } else if (ev.button == OH_NATIVEXCOMPONENT_MIDDLE_BUTTON) {
        out.button = PointerButton::Middle;
    } else if (ev.button == OH_NATIVEXCOMPONENT_LEFT_BUTTON) {
        out.button = PointerButton::Left;
    } else {
        out.button = PointerButton::None;
    }
    switch (ev.action) {
        case OH_NATIVEXCOMPONENT_MOUSE_PRESS: out.kind = InputEventKind::PointerDown; break;
        case OH_NATIVEXCOMPONENT_MOUSE_RELEASE: out.kind = InputEventKind::PointerUp; break;
        case OH_NATIVEXCOMPONENT_MOUSE_MOVE: out.kind = InputEventKind::PointerMove; break;
        default: out.kind = InputEventKind::PointerCancel; break;
    }
    Instance().inputQueue_.Push(out);
}

void OhosAppHost::OnDispatchHoverCB(OH_NativeXComponent* /*component*/, bool isHover) {
    RawInputEvent out{};
    out.kind = isHover ? InputEventKind::HoverEnter : InputEventKind::HoverExit;
    Instance().inputQueue_.Push(out);
}

void OhosAppHost::OnDispatchAxisCB(OH_NativeXComponent* /*component*/,
                                   ArkUI_UIInputEvent* event,
                                   ArkUI_UIInputEvent_Type /*type*/) {
    if (!event) return;
    RawInputEvent out{};
    out.kind = InputEventKind::Wheel;
    out.wheelDeltaY = static_cast<float>(OH_ArkUI_AxisEvent_GetVerticalAxisValue(event));
    out.wheelDeltaX = static_cast<float>(OH_ArkUI_AxisEvent_GetHorizontalAxisValue(event));
    Instance().inputQueue_.Push(out);
}

void OhosAppHost::OnDispatchKeyCB(OH_NativeXComponent* component, void* /*window*/) {
    OH_NativeXComponent_KeyEvent* keyEv = nullptr;
    if (OH_NativeXComponent_GetKeyEvent(component, &keyEv) != OH_NATIVEXCOMPONENT_RESULT_SUCCESS || !keyEv) {
        return;
    }
    OH_NativeXComponent_KeyAction action = OH_NATIVEXCOMPONENT_KEY_ACTION_UNKNOWN;
    OH_NativeXComponent_KeyCode code = KEY_UNKNOWN;
    OH_NativeXComponent_GetKeyEventAction(keyEv, &action);
    OH_NativeXComponent_GetKeyEventCode(keyEv, &code);

    RawInputEvent out{};
    out.kind = (action == OH_NATIVEXCOMPONENT_KEY_ACTION_DOWN) ? InputEventKind::KeyDown : InputEventKind::KeyUp;
    out.keyCode = static_cast<int32_t>(code);
    Instance().inputQueue_.Push(out);
}

void OhosAppHost::OnSoloistFrameCB(long long timestampNs, long long /*targetTimestampNs*/, void* data) {
    auto* self = static_cast<OhosAppHost*>(data);
    if (!self) return;
    self->StepAndRenderFrame(timestampNs);
}

void OhosAppHost::InitGameAppOnRenderThread() {
    if (spriteAtlas_) spriteAtlas_->ClearGpuCache();
    if (textCache_) textCache_->Clear();

    if (!fileSystem_ && resMgr_) {
        fileSystem_ = std::make_unique<OhosFileSystem>(resMgr_, filesDir_);
    }
    if (!audioAssets_ && fileSystem_) {
        audioAssets_ = std::make_unique<AudioAssetManager>(fileSystem_.get(), &audioMixer_);
    }
    if (!spriteAtlas_ && fileSystem_) {
        spriteAtlas_ = std::make_unique<SpriteAtlasManager>(
            fileSystem_.get(), &renderer_, &OhosDecodeImageRGBA8);
        const size_t vramBudget = (deviceType_ == "2in1" || deviceType_ == "tablet")
                                      ? (560u * 1024u * 1024u)
                                      : (480u * 1024u * 1024u);
        spriteAtlas_->SetMaxVramBytes(vramBudget);
    }
    if (!textCache_) {
        textCache_ = std::make_unique<TextAtlasCache>(
            &renderer_,
            [this](const std::string& utf8,
                   double sizePx,
                   uint32_t argb,
                   double maxW,
                   const TextStyleSpec& style) -> TextBitmap {
                RasterizedText rt = textRasterizer_.Rasterize(utf8, sizePx, argb, maxW, style);
                TextBitmap tb{};
                tb.width = rt.width;
                tb.height = rt.height;
                tb.logicalWidth = rt.logicalWidth;
                tb.logicalHeight = rt.logicalHeight;
                tb.rgbaPixels = std::move(rt.rgbaPixels);
                return tb;
            });
    }
    if (!gameApp_ && fileSystem_) {
        gameApp_ = std::make_unique<FvmGameApp>(
            fileSystem_.get(), &renderer_, spriteAtlas_.get(), audioAssets_.get(), textCache_.get());
        gameApp_->Initialize();
        gameApp_->SetSavePickerRequestCallback([this](const std::string& act) {
            {
                std::lock_guard<std::mutex> lock(saveBridgeMutex_);
                pendingSavePickerAction_ = act;
            }
            PushNativeEvent(act);
        });
        gameApp_->SetHighFpsInterpChangedCallback([this](bool enabled) {
            const int targetFps = enabled ? 120 : 60;
            ApplyExpectedFrameRate(60, targetFps, targetFps);
            const int surfaceW = renderer_.GetViewport().surfaceWidth;
            const int surfaceH = renderer_.GetViewport().surfaceHeight;
            gamePerf_.UpdateConfigInfo(targetFps, surfaceW, surfaceH);
            if (gameApp_) {
                gamePerf_.UpdateSceneInfo(gameApp_->GetCurrentRoom() == RoomId::Battle, targetFps,
                                          static_cast<int>(std::lround(currentFps_)));
            }
        });
        const int targetFps = gameApp_->IsHighFpsInterpEnabled() ? 120 : 60;
        ApplyExpectedFrameRate(60, targetFps, targetFps);
        const auto& vp = renderer_.GetViewport();
        gamePerf_.UpdateConfigInfo(targetFps, vp.surfaceWidth, vp.surfaceHeight);
        gamePerf_.UpdateSceneInfo(gameApp_->GetCurrentRoom() == RoomId::Battle, targetFps,
                                  static_cast<int>(std::lround(currentFps_)));
        lastReportedRoom_ = static_cast<int>(gameApp_->GetCurrentRoom());
        const std::string v19 = gameApp_->ExportSaveUpstreamV19Json();
        const uint64_t rev = gameApp_->GetSaveRevision();
        std::lock_guard<std::mutex> lock(saveBridgeMutex_);
        latestV19SaveJson_ = v19;
        lastExportedSaveRev_ = rev;
    }
}

void OhosAppHost::StepAndRenderFrame(long long timestampNs) {
    if (!surfaceAlive_.load(std::memory_order_acquire) || !inForeground_.load(std::memory_order_relaxed)) {
        lastFrameTsNs_ = timestampNs;
        return;
    }

    {
        std::lock_guard<std::mutex> lock(surfaceMutex_);
        if (needInitGl_ && pendingWindow_) {
            if (renderer_.Initialize(pendingWindow_, pendingWidth_, pendingHeight_)) {
                InitGameAppOnRenderThread();
            }
            needInitGl_ = false;
        } else if (needResizeGl_ && renderer_.IsReady()) {
            renderer_.Resize(pendingWidth_, pendingHeight_);
            needResizeGl_ = false;
        }
    }

    if (!renderer_.IsReady() || !gameApp_) {
        return;
    }

    // Consume system Back press requested from the ArkTS UI thread.
    if (backPressPending_.exchange(false, std::memory_order_acq_rel)) {
        gameApp_->HandleBackNavigation();
        canConsumeBack_.store(gameApp_->CanConsumeBack(), std::memory_order_release);
    }

    // Cross-thread save bridge: consume pending ArkTS import, refresh exported v19 on save changes.
    std::string pendingImport;
    {
        std::lock_guard<std::mutex> lock(saveBridgeMutex_);
        if (hasPendingImportSave_) {
            pendingImport = std::move(pendingImportSaveJson_);
            pendingImportSaveJson_.clear();
            hasPendingImportSave_ = false;
        }
    }
    if (!pendingImport.empty()) {
        if (gameApp_->ImportExternalSaveJson(pendingImport)) {
            const std::string v19 = gameApp_->ExportSaveUpstreamV19Json();
            const uint64_t rev = gameApp_->GetSaveRevision();
            std::lock_guard<std::mutex> lock(saveBridgeMutex_);
            latestV19SaveJson_ = v19;
            lastExportedSaveRev_ = rev;
        }
    } else {
        const uint64_t rev = gameApp_->GetSaveRevision();
        bool needsRefresh = false;
        {
            std::lock_guard<std::mutex> lock(saveBridgeMutex_);
            needsRefresh = (rev != lastExportedSaveRev_);
        }
        if (needsRefresh) {
            const std::string v19 = gameApp_->ExportSaveUpstreamV19Json();
            std::lock_guard<std::mutex> lock(saveBridgeMutex_);
            latestV19SaveJson_ = v19;
            lastExportedSaveRev_ = rev;
        }
    }

    if (lowMemoryPending_.exchange(false, std::memory_order_relaxed)) {
        gameApp_->OnLowMemory();
    }

    if (lastFrameTsNs_ == 0) {
        lastFrameTsNs_ = timestampNs;
        fpsWindowStartNs_ = timestampNs;
    }
    double dtSec = static_cast<double>(timestampNs - lastFrameTsNs_) * 1e-9;
    lastFrameTsNs_ = timestampNs;
    dtSec = std::clamp(dtSec, 0.0, 0.1);

    ++fpsFrameCounter_;
    const double fpsElapsed = static_cast<double>(timestampNs - fpsWindowStartNs_) * 1e-9;
    if (fpsElapsed >= 0.5) {
        currentFps_ = static_cast<double>(fpsFrameCounter_) / fpsElapsed;
        fpsFrameCounter_ = 0;
        fpsWindowStartNs_ = timestampNs;
    }

    ProcessInputEvents();

    // Fixed 60Hz logic timestep; pass edge-triggered input on first sub-step only
    accumulatorSec_ += dtSec;
    int subSteps = 0;
    bool consumedEdges = false;
    while (accumulatorSec_ >= kLogicDt && subSteps < 4) {
        ++logicTicks_;
        if (consumedEdges) {
            inputState_.BeginFrame();
            inputState_.lastKeyCode = 0;
        }
        gameApp_->Tick(inputState_, currentFps_, deviceType_);
        consumedEdges = true;
        accumulatorSec_ -= kLogicDt;
        ++subSteps;
    }
    // Always process at least once if an edge input arrived between accumulator boundaries
    if (!consumedEdges &&
        (inputState_.leftPressed || inputState_.leftReleased ||
         inputState_.rightPressed || inputState_.rightReleased ||
         inputState_.lastKeyCode != 0)) {
        gameApp_->Tick(inputState_, currentFps_, deviceType_);
    }

    canConsumeBack_.store(gameApp_->CanConsumeBack(), std::memory_order_release);
    const bool highFpsInterp = gameApp_->IsHighFpsInterpEnabled();
    if (highFpsInterp) {
        gameApp_->SetRenderAlpha(
            static_cast<float>(std::clamp(accumulatorSec_ / kLogicDt, 0.0, 1.0)));
    } else {
        gameApp_->SetRenderAlpha(1.0f);
    }
    if (gamePerf_.IsActive()) {
        const int roomNow = static_cast<int>(gameApp_->GetCurrentRoom());
        if (roomNow != lastReportedRoom_) {
            lastReportedRoom_ = roomNow;
            const int targetFps = highFpsInterp ? 120 : 60;
            const auto& vp = renderer_.GetViewport();
            gamePerf_.UpdateConfigInfo(targetFps, vp.surfaceWidth, vp.surfaceHeight);
            gamePerf_.UpdateSceneInfo(gameApp_->GetCurrentRoom() == RoomId::Battle, targetFps,
                                      static_cast<int>(std::lround(currentFps_)));
        }
    }
    gameApp_->Render();
    if (!firstFrameRendered_.load(std::memory_order_acquire)) {
        NotifyFirstFrameRendered();
    }

    {
        std::lock_guard<std::mutex> lock(statsMutex_);
        statsSnapshot_.fps = currentFps_;
        statsSnapshot_.logicTicks = logicTicks_;
        statsSnapshot_.drawCalls = renderer_.GetLastFrameDrawCalls();
        statsSnapshot_.quads = renderer_.GetLastFrameQuadCount();
        statsSnapshot_.vramBytes = spriteAtlas_
            ? static_cast<uint64_t>(spriteAtlas_->GetCurrentVramBytes()) : 0;
        statsSnapshot_.asyncDecodedPages = spriteAtlas_
            ? static_cast<uint64_t>(spriteAtlas_->GetAsyncDecodedPageCount()) : 0;
        statsSnapshot_.gpuCaps = renderer_.GetCapabilities();
        statsSnapshot_.audioActive = audioOutput_.IsRunning();
        statsSnapshot_.gamePerfActive = gamePerf_.IsActive();
        statsSnapshot_.surfaceWidth = renderer_.GetViewport().surfaceWidth;
        statsSnapshot_.surfaceHeight = renderer_.GetViewport().surfaceHeight;
    }
}

void OhosAppHost::ProcessInputEvents() {
    inputState_.BeginFrame();
    inputState_.lastKeyCode = 0;
    inputQueue_.Drain(inputScratch_);
    const auto& vp = renderer_.GetViewport();

    for (const auto& ev : inputScratch_) {
        ++inputState_.totalEventsReceived;
        if (ev.kind == InputEventKind::HoverEnter) {
            inputState_.hovered = true;
            continue;
        }
        if (ev.kind == InputEventKind::HoverExit) {
            inputState_.hovered = false;
            continue;
        }
        if (ev.kind == InputEventKind::Wheel) {
            inputState_.wheelDeltaX += ev.wheelDeltaX;
            inputState_.wheelDeltaY += ev.wheelDeltaY;
            continue;
        }
        if (ev.kind == InputEventKind::KeyDown) {
            inputState_.lastKeyCode = ev.keyCode;
            if (ev.keyCode == 2050 && gameApp_ && gameApp_->GetCurrentRoom() == RoomId::Battle) {
                const bool nextPaused = !gameApp_->GetBattleWorld().IsPaused();
                gameApp_->SetPaused(nextPaused);
            }
            continue;
        }
        if (ev.kind == InputEventKind::KeyUp) {
            continue;
        }

        float lx = 0.0f, ly = 0.0f;
        vp.SurfaceToLogical(ev.surfaceX, ev.surfaceY, lx, ly);
        inputState_.mouseX = lx;
        inputState_.mouseY = ly;
        inputState_.lastWasTouch = ev.isTouch;

        if (ev.kind == InputEventKind::PointerDown) {
            inputState_.lastPressX = lx;
            inputState_.lastPressY = ly;
            if (ev.button == PointerButton::Right) {
                inputState_.rightHeld = true;
                inputState_.rightPressed = true;
            } else {
                inputState_.leftHeld = true;
                inputState_.leftPressed = true;
            }
        } else if (ev.kind == InputEventKind::PointerUp || ev.kind == InputEventKind::PointerCancel) {
            if (ev.button == PointerButton::Right) {
                inputState_.rightHeld = false;
                inputState_.rightReleased = true;
            } else {
                inputState_.leftHeld = false;
                inputState_.leftReleased = true;
            }
        }
    }
}

} // namespace fvm
