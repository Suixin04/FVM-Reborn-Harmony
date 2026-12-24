#pragma once

#include <string>

namespace fvm {

// Dynamic runtime bridge to HMS GameServiceKit (libgame_performance.z.so).
// Activates thermal & scene scheduling acceleration on real HarmonyOS devices,
// while safely no-oping on emulators where HMS game_performance daemon is absent.
class OhosGamePerformance {
public:
    OhosGamePerformance() = default;
    ~OhosGamePerformance();

    bool Initialize(const std::string& bundleName, const std::string& appVersion);
    void Shutdown();
    bool IsActive() const { return active_; }

    // v3.2.0 GameServiceKit scene awareness. Every symbol is resolved dynamically
    // and missing symbols degrade to a logged no-op.
    void UpdatePackageInfo();
    void UpdateConfigInfo(int targetFps, int widthPx, int heightPx);
    void UpdateSceneInfo(bool inBattle, int targetFps, int currentFps);

private:
    void* libHandle_ = nullptr;
    bool active_ = false;
    std::string bundleName_;
    std::string appVersion_;
};

} // namespace fvm
