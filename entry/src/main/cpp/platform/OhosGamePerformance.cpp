#include "platform/OhosGamePerformance.h"
#include "platform/OhosLog.h"

#include <GameServiceKit/game_performance.h>
#include <dlfcn.h>

#include <algorithm>
#include <cstdio>

namespace fvm {

namespace {
using CreateInitParamsFn = GamePerformance_ErrorCode (*)(GamePerformance_InitParameters**);
using DestroyInitParamsFn = GamePerformance_ErrorCode (*)(GamePerformance_InitParameters**);
using SetBundleNameFn = GamePerformance_ErrorCode (*)(GamePerformance_InitParameters*, const char*);
using SetAppVersionFn = GamePerformance_ErrorCode (*)(GamePerformance_InitParameters*, const char*);
using InitFn = GamePerformance_ErrorCode (*)(GamePerformance_InitParameters*);

using CreatePackageInfoFn = GamePerformance_ErrorCode (*)(GamePerformance_PackageInfo**);
using DestroyPackageInfoFn = GamePerformance_ErrorCode (*)(GamePerformance_PackageInfo**);
using SetPackageStringFn = GamePerformance_ErrorCode (*)(GamePerformance_PackageInfo*, const char*);
using SetEngineTypeFn = GamePerformance_ErrorCode (*)(GamePerformance_PackageInfo*, GamePerformance_EngineType);
using SetGameTypeFn = GamePerformance_ErrorCode (*)(GamePerformance_PackageInfo*, GamePerformance_GameType);
using SetVulkanSupportedFn = GamePerformance_ErrorCode (*)(GamePerformance_PackageInfo*, bool);
using UpdatePackageInfoFn = GamePerformance_ErrorCode (*)(GamePerformance_PackageInfo*);

using CreateConfigInfoFn = GamePerformance_ErrorCode (*)(GamePerformance_ConfigInfo**);
using DestroyConfigInfoFn = GamePerformance_ErrorCode (*)(GamePerformance_ConfigInfo**);
using SetConfigInt64Fn = GamePerformance_ErrorCode (*)(GamePerformance_ConfigInfo*, int64_t);
using SetConfigStringFn = GamePerformance_ErrorCode (*)(GamePerformance_ConfigInfo*, const char*);
using SetConfigPqlFn = GamePerformance_ErrorCode (*)(GamePerformance_ConfigInfo*,
                                                     GamePerformance_PictureQualityLevel);
using UpdateConfigInfoFn = GamePerformance_ErrorCode (*)(GamePerformance_ConfigInfo*);

using CreateSceneInfoFn = GamePerformance_ErrorCode (*)(GamePerformance_SceneInfo**);
using DestroySceneInfoFn = GamePerformance_ErrorCode (*)(GamePerformance_SceneInfo**);
using SetSceneIdFn = GamePerformance_ErrorCode (*)(GamePerformance_SceneInfo*, int64_t);
using SetSceneStringFn = GamePerformance_ErrorCode (*)(GamePerformance_SceneInfo*, const char*);
using SetSceneImportanceFn = GamePerformance_ErrorCode (*)(GamePerformance_SceneInfo*,
                                                           GamePerformance_SceneImportanceLevel);
using SetSceneInt64Fn = GamePerformance_ErrorCode (*)(GamePerformance_SceneInfo*, int64_t);
using UpdateSceneInfoFn = GamePerformance_ErrorCode (*)(GamePerformance_SceneInfo*);
} // namespace

OhosGamePerformance::~OhosGamePerformance() {
    Shutdown();
}

bool OhosGamePerformance::Initialize(const std::string& bundleName, const std::string& appVersion) {
    if (active_) return true;
    libHandle_ = dlopen("libgame_performance.z.so", RTLD_LAZY);
    if (!libHandle_) {
        FVM_LOGI("HMS GamePerformance library not present (expected on emulator): %s", dlerror());
        return false;
    }
    auto createParams = reinterpret_cast<CreateInitParamsFn>(dlsym(libHandle_, "HMS_GamePerformance_CreateInitParameters"));
    auto destroyParams = reinterpret_cast<DestroyInitParamsFn>(dlsym(libHandle_, "HMS_GamePerformance_DestroyInitParameters"));
    auto setBundle = reinterpret_cast<SetBundleNameFn>(dlsym(libHandle_, "HMS_GamePerformance_InitParameters_SetBundleName"));
    auto setVer = reinterpret_cast<SetAppVersionFn>(dlsym(libHandle_, "HMS_GamePerformance_InitParameters_SetAppVersion"));
    auto initFn = reinterpret_cast<InitFn>(dlsym(libHandle_, "HMS_GamePerformance_Init"));

    if (!createParams || !destroyParams || !setBundle || !setVer || !initFn) {
        FVM_LOGW("HMS GamePerformance symbols incomplete, skipping");
        Shutdown();
        return false;
    }

    GamePerformance_InitParameters* params = nullptr;
    if (createParams(&params) != GAME_PERFORMANCE_SUCCESS || !params) {
        Shutdown();
        return false;
    }
    setBundle(params, bundleName.c_str());
    setVer(params, appVersion.c_str());
    const GamePerformance_ErrorCode rc = initFn(params);
    destroyParams(&params);
    if (rc == GAME_PERFORMANCE_SUCCESS) {
        active_ = true;
        bundleName_ = bundleName;
        appVersion_ = appVersion;
        FVM_LOGI("HMS GamePerformance Kit initialized (bundle=%s)", bundleName.c_str());
        UpdatePackageInfo();
        return true;
    }
    FVM_LOGI("HMS GamePerformance init returned %d (normal on emulator), continuing gracefully", static_cast<int>(rc));
    Shutdown();
    return false;
}

void OhosGamePerformance::Shutdown() {
    active_ = false;
    bundleName_.clear();
    appVersion_.clear();
    if (libHandle_) {
        dlclose(libHandle_);
        libHandle_ = nullptr;
    }
}

void OhosGamePerformance::UpdatePackageInfo() {
    if (!active_ || !libHandle_) return;

    auto createInfo = reinterpret_cast<CreatePackageInfoFn>(
        dlsym(libHandle_, "HMS_GamePerformance_CreatePackageInfo"));
    auto destroyInfo = reinterpret_cast<DestroyPackageInfoFn>(
        dlsym(libHandle_, "HMS_GamePerformance_DestroyPackageInfo"));
    auto setPkgBundle = reinterpret_cast<SetPackageStringFn>(
        dlsym(libHandle_, "HMS_GamePerformance_PackageInfo_SetBundleName"));
    auto setPkgVersion = reinterpret_cast<SetPackageStringFn>(
        dlsym(libHandle_, "HMS_GamePerformance_PackageInfo_SetAppVersion"));
    auto setEngine = reinterpret_cast<SetEngineTypeFn>(
        dlsym(libHandle_, "HMS_GamePerformance_PackageInfo_SetEngineType"));
    auto setGame = reinterpret_cast<SetGameTypeFn>(
        dlsym(libHandle_, "HMS_GamePerformance_PackageInfo_SetGameType"));
    auto setVulkan = reinterpret_cast<SetVulkanSupportedFn>(
        dlsym(libHandle_, "HMS_GamePerformance_PackageInfo_SetVulkanSupported"));
    auto updateInfo = reinterpret_cast<UpdatePackageInfoFn>(
        dlsym(libHandle_, "HMS_GamePerformance_UpdatePackageInfo"));

    if (!createInfo || !destroyInfo || !setPkgBundle || !setPkgVersion ||
        !setEngine || !setGame || !setVulkan || !updateInfo) {
        FVM_LOGI("HMS GamePerformance package info symbols unavailable, skipping");
        return;
    }

    GamePerformance_PackageInfo* info = nullptr;
    if (createInfo(&info) != GAME_PERFORMANCE_SUCCESS || !info) {
        FVM_LOGI("HMS GamePerformance CreatePackageInfo failed, skipping");
        return;
    }
    setPkgBundle(info, bundleName_.c_str());
    setPkgVersion(info, appVersion_.c_str());
    setEngine(info, GAME_PERFORMANCE_ENGINE_TYPE_OTHERS);
    setGame(info, GAME_PERFORMANCE_GAME_TYPE_OTHERS);
    setVulkan(info, false);
    const GamePerformance_ErrorCode rc = updateInfo(info);
    destroyInfo(&info);
    if (rc != GAME_PERFORMANCE_SUCCESS) {
        FVM_LOGI("HMS GamePerformance UpdatePackageInfo returned %d", static_cast<int>(rc));
    }
}

void OhosGamePerformance::UpdateConfigInfo(int targetFps, int widthPx, int heightPx) {
    if (!active_ || !libHandle_) return;

    auto createInfo = reinterpret_cast<CreateConfigInfoFn>(
        dlsym(libHandle_, "HMS_GamePerformance_CreateConfigInfo"));
    auto destroyInfo = reinterpret_cast<DestroyConfigInfoFn>(
        dlsym(libHandle_, "HMS_GamePerformance_DestroyConfigInfo"));
    auto setMaxFrameRate = reinterpret_cast<SetConfigInt64Fn>(
        dlsym(libHandle_, "HMS_GamePerformance_ConfigInfo_SetMaxFrameRate"));
    auto setCurrentFrameRate = reinterpret_cast<SetConfigInt64Fn>(
        dlsym(libHandle_, "HMS_GamePerformance_ConfigInfo_SetCurrentFrameRate"));
    auto setMaxResolution = reinterpret_cast<SetConfigStringFn>(
        dlsym(libHandle_, "HMS_GamePerformance_ConfigInfo_SetMaxResolution"));
    auto setCurrentResolution = reinterpret_cast<SetConfigStringFn>(
        dlsym(libHandle_, "HMS_GamePerformance_ConfigInfo_SetCurrentResolution"));
    auto setMaxPql = reinterpret_cast<SetConfigPqlFn>(
        dlsym(libHandle_, "HMS_GamePerformance_ConfigInfo_SetMaxPictureQualityLevel"));
    auto setCurrentPql = reinterpret_cast<SetConfigPqlFn>(
        dlsym(libHandle_, "HMS_GamePerformance_ConfigInfo_SetCurrentPictureQualityLevel"));
    auto updateInfo = reinterpret_cast<UpdateConfigInfoFn>(
        dlsym(libHandle_, "HMS_GamePerformance_UpdateConfigInfo"));

    if (!createInfo || !destroyInfo || !setMaxFrameRate || !setCurrentFrameRate ||
        !setMaxResolution || !setCurrentResolution || !setMaxPql || !setCurrentPql || !updateInfo) {
        FVM_LOGI("HMS GamePerformance config info symbols unavailable, skipping");
        return;
    }

    const int clampedFps = std::clamp(targetFps, 1, 144);
    const int width = widthPx > 0 ? widthPx : 1920;
    const int height = heightPx > 0 ? heightPx : 1080;
    char resolution[48];
    std::snprintf(resolution, sizeof(resolution), "%dx%d", width, height);

    GamePerformance_ConfigInfo* info = nullptr;
    if (createInfo(&info) != GAME_PERFORMANCE_SUCCESS || !info) {
        FVM_LOGI("HMS GamePerformance CreateConfigInfo failed, skipping");
        return;
    }
    setMaxFrameRate(info, static_cast<int64_t>(120));
    setCurrentFrameRate(info, static_cast<int64_t>(clampedFps));
    setMaxResolution(info, resolution);
    setCurrentResolution(info, resolution);
    setMaxPql(info, GAME_PERFORMANCE_PQL_HD);
    setCurrentPql(info, GAME_PERFORMANCE_PQL_HD);
    const GamePerformance_ErrorCode rc = updateInfo(info);
    destroyInfo(&info);
    if (rc != GAME_PERFORMANCE_SUCCESS) {
        FVM_LOGI("HMS GamePerformance UpdateConfigInfo returned %d", static_cast<int>(rc));
    }
}

void OhosGamePerformance::UpdateSceneInfo(bool inBattle, int targetFps, int currentFps) {
    if (!active_ || !libHandle_) return;

    auto createInfo = reinterpret_cast<CreateSceneInfoFn>(
        dlsym(libHandle_, "HMS_GamePerformance_CreateSceneInfo"));
    auto destroyInfo = reinterpret_cast<DestroySceneInfoFn>(
        dlsym(libHandle_, "HMS_GamePerformance_DestroySceneInfo"));
    auto setSceneId = reinterpret_cast<SetSceneIdFn>(
        dlsym(libHandle_, "HMS_GamePerformance_SceneInfo_SetSceneID"));
    auto setDescription = reinterpret_cast<SetSceneStringFn>(
        dlsym(libHandle_, "HMS_GamePerformance_SceneInfo_SetDescription"));
    auto setImportance = reinterpret_cast<SetSceneImportanceFn>(
        dlsym(libHandle_, "HMS_GamePerformance_SceneInfo_SetImportanceLevel"));
    auto setMaxFrameRate = reinterpret_cast<SetSceneInt64Fn>(
        dlsym(libHandle_, "HMS_GamePerformance_SceneInfo_SetMaxFrameRate"));
    auto setCurrentFrameRate = reinterpret_cast<SetSceneInt64Fn>(
        dlsym(libHandle_, "HMS_GamePerformance_SceneInfo_SetCurrentFrameRate"));
    auto updateInfo = reinterpret_cast<UpdateSceneInfoFn>(
        dlsym(libHandle_, "HMS_GamePerformance_UpdateSceneInfo"));

    if (!createInfo || !destroyInfo || !setSceneId || !setDescription || !setImportance ||
        !setMaxFrameRate || !setCurrentFrameRate || !updateInfo) {
        FVM_LOGI("HMS GamePerformance scene info symbols unavailable, skipping");
        return;
    }

    const int target = std::clamp(targetFps, 1, 144);
    const int current = std::clamp(currentFps, 1, 144);
    const int64_t sceneId = inBattle ? 7 : 4;
    const GamePerformance_SceneImportanceLevel importance = inBattle
        ? GAME_PERFORMANCE_SIL_LEVEL5
        : GAME_PERFORMANCE_SIL_LEVEL3;
    const char* description = inBattle ? "battle" : "town";

    GamePerformance_SceneInfo* info = nullptr;
    if (createInfo(&info) != GAME_PERFORMANCE_SUCCESS || !info) {
        FVM_LOGI("HMS GamePerformance CreateSceneInfo failed, skipping");
        return;
    }
    setSceneId(info, sceneId);
    setDescription(info, description);
    setImportance(info, importance);
    setMaxFrameRate(info, static_cast<int64_t>(target));
    setCurrentFrameRate(info, static_cast<int64_t>(current));
    const GamePerformance_ErrorCode rc = updateInfo(info);
    destroyInfo(&info);
    if (rc != GAME_PERFORMANCE_SUCCESS) {
        FVM_LOGI("HMS GamePerformance UpdateSceneInfo returned %d", static_cast<int>(rc));
    }
}

} // namespace fvm
