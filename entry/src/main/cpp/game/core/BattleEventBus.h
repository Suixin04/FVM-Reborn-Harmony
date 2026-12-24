#pragma once

#include <string>
#include <vector>

namespace fvm {

struct SfxEvent {
    std::string soundName;
    float volume = 1.0f;
};

struct VfxEvent {
    std::string spriteName;
    float x = 0.0f;
    float y = 0.0f;
    float scale = 1.6f;
    int durationFrames = 24;
};

// Lightweight decoupled event queue emitted by card/enemy/bullet behaviors
// and consumed each frame by FvmGameApp (for OHAudio SFX & animated VFX overlays).
// Zero external dependencies; completely safe in Headless tests.
class BattleEventBus {
public:
    static BattleEventBus& Instance() {
        static BattleEventBus inst;
        return inst;
    }

    void EmitSfx(std::string name, float volume = 1.0f) {
        if (sfx_.size() < 64) {
            sfx_.push_back({std::move(name), volume});
        }
    }

    void EmitVfx(std::string spriteName, float x, float y, float scale = 1.6f, int durationFrames = 24) {
        if (vfx_.size() < 64) {
            vfx_.push_back({std::move(spriteName), x, y, scale, durationFrames});
        }
    }

    void Drain(std::vector<SfxEvent>& outSfx, std::vector<VfxEvent>& outVfx) {
        outSfx.swap(sfx_);
        sfx_.clear();
        outVfx.swap(vfx_);
        vfx_.clear();
    }

    void Clear() {
        sfx_.clear();
        vfx_.clear();
    }

private:
    std::vector<SfxEvent> sfx_;
    std::vector<VfxEvent> vfx_;
};

} // namespace fvm
