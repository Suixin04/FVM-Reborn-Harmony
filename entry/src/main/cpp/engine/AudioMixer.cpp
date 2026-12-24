#include "engine/AudioMixer.h"

#include <algorithm>
#include <cmath>
#include <cstring>

namespace fvm {

namespace {
constexpr float kTwoPi = 6.28318530717958647692f;
}

AudioMixer::AudioMixer() = default;

void AudioMixer::RegisterClip(const std::string& id, AudioClip clip) {
    std::lock_guard<std::mutex> lock(mutex_);
    clips_[id] = std::move(clip);
}

void AudioMixer::PlaySfx(const std::string& id, float volume, uint32_t minIntervalMs) {
    std::lock_guard<std::mutex> lock(mutex_);
    auto it = clips_.find(id);
    if (it == clips_.end() || it->second.pcmInterleaved.empty()) {
        return;
    }
    const uint64_t nowMs = (sampleClockFrames_ * 1000ULL) / kSampleRate;
    auto lastIt = lastPlayMs_.find(id);
    if (lastIt != lastPlayMs_.end() && (nowMs - lastIt->second) < minIntervalMs) {
        return;
    }
    lastPlayMs_[id] = nowMs;

    for (auto& v : voices_) {
        if (!v.active) {
            v = Voice{};
            v.active = true;
            v.procedural = false;
            v.loop = false;
            v.volume = std::clamp(volume, 0.0f, 2.0f);
            v.clip = &it->second;
            v.frameCursor = 0;
            return;
        }
    }
}

void AudioMixer::PlayBgm(const std::string& id, float volume, bool loop) {
    std::lock_guard<std::mutex> lock(mutex_);
    auto it = clips_.find(id);
    if (it == clips_.end() || it->second.pcmInterleaved.empty()) {
        bgmVoice_.active = false;
        return;
    }
    bgmVoice_ = Voice{};
    bgmVoice_.active = true;
    bgmVoice_.procedural = false;
    bgmVoice_.loop = loop;
    bgmVoice_.volume = std::clamp(volume, 0.0f, 1.5f);
    bgmVoice_.clip = &it->second;
    bgmVoice_.frameCursor = 0;
}

void AudioMixer::StopBgm() {
    std::lock_guard<std::mutex> lock(mutex_);
    bgmVoice_.active = false;
}

void AudioMixer::PlayProceduralChime(float freqHz, float durationSec, float volume) {
    std::lock_guard<std::mutex> lock(mutex_);
    for (auto& v : voices_) {
        if (!v.active) {
            v = Voice{};
            v.active = true;
            v.procedural = true;
            v.freqHz = std::clamp(freqHz, 120.0f, 2400.0f);
            v.durationSec = std::clamp(durationSec, 0.02f, 1.0f);
            v.volume = std::clamp(volume, 0.0f, 0.8f);
            v.phase = 0.0f;
            v.elapsedSec = 0.0f;
            return;
        }
    }
}

void AudioMixer::SetMasterVolume(float vol) {
    masterVolume_.store(std::clamp(vol, 0.0f, 1.0f), std::memory_order_relaxed);
}

void AudioMixer::SetMuted(bool muted) {
    muted_.store(muted, std::memory_order_relaxed);
}

bool AudioMixer::IsMuted() const {
    return muted_.load(std::memory_order_relaxed);
}

void AudioMixer::SetBgmVolume(float volume) {
    bgmVolume_.store(std::clamp(volume, 0.0f, 1.0f), std::memory_order_relaxed);
}

float AudioMixer::GetBgmVolume() const {
    return bgmVolume_.load(std::memory_order_relaxed);
}

void AudioMixer::SetSfxVolume(float volume) {
    sfxVolume_.store(std::clamp(volume, 0.0f, 1.0f), std::memory_order_relaxed);
    sfxVolumeApplied_.store(true, std::memory_order_relaxed);
}

float AudioMixer::GetSfxVolume() const {
    return sfxVolume_.load(std::memory_order_relaxed);
}

void AudioMixer::MixIntoS16(int16_t* outStereoFrames, size_t frameCount) {
    if (!outStereoFrames || frameCount == 0) {
        return;
    }
    if (muted_.load(std::memory_order_relaxed)) {
        std::memset(outStereoFrames, 0, frameCount * kChannels * sizeof(int16_t));
        return;
    }

    const float master = masterVolume_.load(std::memory_order_relaxed);
    const float bgmGain = bgmVolume_.load(std::memory_order_relaxed);
    const float sfxGain = sfxVolumeApplied_.load(std::memory_order_relaxed)
                              ? sfxVolume_.load(std::memory_order_relaxed)
                              : 1.0f;
    std::unique_lock<std::mutex> lock(mutex_, std::try_to_lock);
    if (!lock.owns_lock()) {
        std::memset(outStereoFrames, 0, frameCount * kChannels * sizeof(int16_t));
        return;
    }

    const float invSr = 1.0f / static_cast<float>(kSampleRate);
    for (size_t i = 0; i < frameCount; ++i) {
        float mixL = 0.0f;
        float mixR = 0.0f;

        auto sampleVoice = [&](Voice& v, float channelGain) {
            if (!v.active) {
                return;
            }
            if (v.procedural) {
                const float t = v.elapsedSec / v.durationSec;
                if (t >= 1.0f) {
                    v.active = false;
                    return;
                }
                const float attack = std::min(1.0f, v.elapsedSec * 120.0f);
                const float decay = (1.0f - t) * (1.0f - t);
                const float env = attack * decay * v.volume * channelGain;
                const float s = (0.72f * std::sin(v.phase) + 0.28f * std::sin(v.phase * 2.0f)) * env;
                mixL += s;
                mixR += s;
                v.phase += kTwoPi * v.freqHz * invSr;
                if (v.phase > kTwoPi) {
                    v.phase -= kTwoPi;
                }
                v.elapsedSec += invSr;
            } else if (v.clip) {
                const size_t totalFrames = v.clip->pcmInterleaved.size() / 2;
                if (v.frameCursor >= totalFrames) {
                    if (v.loop && totalFrames > 0) {
                        v.frameCursor = 0;
                    } else {
                        v.active = false;
                        return;
                    }
                }
                const float gain = v.volume * channelGain;
                mixL += v.clip->pcmInterleaved[v.frameCursor * 2] * gain;
                mixR += v.clip->pcmInterleaved[v.frameCursor * 2 + 1] * gain;
                ++v.frameCursor;
            }
        };

        sampleVoice(bgmVoice_, bgmGain);
        for (auto& v : voices_) {
            sampleVoice(v, sfxGain);
        }

        // Soft limiter to prevent clipping under dense wave SFX
        mixL = std::tanh(mixL * master);
        mixR = std::tanh(mixR * master);

        outStereoFrames[i * 2] = static_cast<int16_t>(std::clamp(mixL, -1.0f, 1.0f) * 32767.0f);
        outStereoFrames[i * 2 + 1] = static_cast<int16_t>(std::clamp(mixR, -1.0f, 1.0f) * 32767.0f);
    }

    sampleClockFrames_ += frameCount;
}

} // namespace fvm
