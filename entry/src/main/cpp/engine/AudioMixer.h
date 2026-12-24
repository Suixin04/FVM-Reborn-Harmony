#pragma once

#include <array>
#include <atomic>
#include <cstdint>
#include <mutex>
#include <string>
#include <unordered_map>
#include <vector>

namespace fvm {

struct AudioClip {
    std::vector<float> pcmInterleaved; // stereo float32 [-1..1]
    uint32_t sampleRate = 48000;
    uint32_t channels = 2;
};

class AudioMixer {
public:
    static constexpr uint32_t kSampleRate = 48000;
    static constexpr uint32_t kChannels = 2;
    static constexpr size_t kMaxVoices = 32;

    AudioMixer();

    void RegisterClip(const std::string& id, AudioClip clip);
    // Play a registered clip with per-id rate limit (ms) matching FVM-Reborn v3.0.0 SFX throttling
    void PlaySfx(const std::string& id, float volume = 1.0f, uint32_t minIntervalMs = 35);
    void PlayBgm(const std::string& id, float volume = 0.7f, bool loop = true);
    void StopBgm();

    // Procedural pleasant chime for Phase 0 smoke verification & UI feedback fallback
    void PlayProceduralChime(float freqHz = 587.33f, float durationSec = 0.14f, float volume = 0.28f);

    void SetMasterVolume(float vol);
    void SetMuted(bool muted);
    bool IsMuted() const;
    void SetBgmVolume(float volume);
    float GetBgmVolume() const;
    void SetSfxVolume(float volume);
    float GetSfxVolume() const;

    // Called from OHAudio high-priority audio callback thread: fills stereo S16LE buffer
    void MixIntoS16(int16_t* outStereoFrames, size_t frameCount);

private:
    struct Voice {
        bool active = false;
        bool procedural = false;
        bool loop = false;
        float volume = 1.0f;
        const AudioClip* clip = nullptr;
        size_t frameCursor = 0;

        // Procedural tone state
        float phase = 0.0f;
        float freqHz = 440.0f;
        float elapsedSec = 0.0f;
        float durationSec = 0.1f;
    };

    std::mutex mutex_;
    std::unordered_map<std::string, AudioClip> clips_;
    std::unordered_map<std::string, uint64_t> lastPlayMs_;
    std::array<Voice, kMaxVoices> voices_{};
    Voice bgmVoice_{};
    std::atomic<float> masterVolume_{0.85f};
    std::atomic<float> bgmVolume_{0.85f};
    std::atomic<float> sfxVolume_{0.85f};
    std::atomic<bool> sfxVolumeApplied_{false};
    std::atomic<bool> muted_{false};
    uint64_t sampleClockFrames_ = 0;
};

} // namespace fvm
