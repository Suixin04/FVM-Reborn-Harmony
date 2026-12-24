#pragma once

#include "engine/AudioMixer.h"
#include "engine/IFileSystem.h"

#include <memory>
#include <string>
#include <unordered_map>
#include <unordered_set>

namespace fvm {

struct SoundMeta {
    std::string name;
    std::string audioGroup; // "music" or "sound"
    std::string file;
    float volume = 1.0f;
    float durationSec = 0.0f;
};

// Loads 77 OGG Vorbis tracks from packs/audio.fvmpak using stb_vorbis
// and feeds decoded PCM clips into AudioMixer (lazy decode on first play).
class AudioAssetManager {
public:
    AudioAssetManager(IFileSystem* fs, AudioMixer* mixer);
    ~AudioAssetManager() = default;

    bool Initialize();
    size_t GetTrackCount() const { return tracks_.size(); }

    void PlaySfx(const std::string& soundName, float volumeScale = 1.0f, uint32_t minIntervalMs = 35);
    void PlayBgm(const std::string& musicName, float volumeScale = 0.65f, bool loop = true);
    void StopBgm();
    const std::string& GetCurrentBgm() const { return currentBgm_; }

    // Stage 6A: independent BGM / SFX gain & mute pass-through to AudioMixer.
    void SetBgmVolume(float volume);
    float GetBgmVolume() const;
    void SetSfxVolume(float volume);
    float GetSfxVolume() const;
    void SetMuted(bool muted);
    bool IsMuted() const;

private:
    bool EnsureDecoded(const std::string& soundName);

    IFileSystem* fs_ = nullptr;
    AudioMixer* mixer_ = nullptr;
    std::unique_ptr<IFileSystem::MountedPack> pack_;
    std::unordered_map<std::string, SoundMeta> tracks_;
    std::unordered_set<std::string> decoded_;
    std::string currentBgm_;
};

} // namespace fvm
