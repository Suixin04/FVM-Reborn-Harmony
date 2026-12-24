#include "engine/AudioAssetManager.h"
#include "engine/JsonLite.h"
#include "platform/OhosLog.h"

#include <cstdlib>
#include <vector>

#define STB_VORBIS_HEADER_ONLY
#include "third_party/stb_vorbis.c"

namespace fvm {

AudioAssetManager::AudioAssetManager(IFileSystem* fs, AudioMixer* mixer)
    : fs_(fs), mixer_(mixer) {}

bool AudioAssetManager::Initialize() {
    if (!fs_ || !mixer_) return false;
    pack_ = fs_->OpenAssetPack("packs/audio.fvmpak");
    if (!pack_ || !pack_->reader.IsOpen()) {
        FVM_LOGW("AudioAssetManager: failed to mount packs/audio.fvmpak");
        return false;
    }
    std::vector<uint8_t> manifestBytes;
    if (!pack_->reader.ReadEntryBytes("audio_manifest.json", manifestBytes)) {
        FVM_LOGE("AudioAssetManager: missing audio_manifest.json");
        return false;
    }
    JsonValue root;
    std::string err;
    if (!ParseJsonLenient(reinterpret_cast<const char*>(manifestBytes.data()), manifestBytes.size(), root, &err)) {
        FVM_LOGE("AudioAssetManager: parse manifest failed: %s", err.c_str());
        return false;
    }
    const JsonValue* arr = root.Get("sounds");
    if (!arr || !arr->IsArray()) {
        return false;
    }
    tracks_.clear();
    tracks_.reserve(arr->arrVal.size());
    for (const auto& s : arr->arrVal) {
        SoundMeta m{};
        m.name = s.GetString("name");
        m.audioGroup = s.GetString("audioGroup", "sound");
        m.file = s.GetString("file");
        m.volume = s.GetFloat("volume", 1.0f);
        m.durationSec = s.GetFloat("durationSec", 0.0f);
        if (!m.name.empty() && !m.file.empty()) {
            tracks_[m.name] = std::move(m);
        }
    }
    FVM_LOGI("AudioAssetManager ready: %zu tracks indexed", tracks_.size());
    return !tracks_.empty();
}

bool AudioAssetManager::EnsureDecoded(const std::string& soundName) {
    if (decoded_.count(soundName) > 0) {
        return true;
    }
    if (!pack_ || !mixer_) return false;
    auto it = tracks_.find(soundName);
    if (it == tracks_.end()) return false;

    std::vector<uint8_t> oggBytes;
    if (!pack_->reader.ReadEntryBytes(it->second.file, oggBytes) || oggBytes.empty()) {
        FVM_LOGW("AudioAssetManager: missing OGG entry %s", it->second.file.c_str());
        return false;
    }

    int channels = 0;
    int sampleRate = 0;
    short* pcm16 = nullptr;
    const int frames = stb_vorbis_decode_memory(
        oggBytes.data(), static_cast<int>(oggBytes.size()), &channels, &sampleRate, &pcm16);
    if (frames <= 0 || !pcm16 || channels <= 0) {
        if (pcm16) std::free(pcm16);
        FVM_LOGW("AudioAssetManager: stb_vorbis decode failed for %s", soundName.c_str());
        return false;
    }

    AudioClip clip{};
    clip.sampleRate = AudioMixer::kSampleRate;
    clip.channels = 2;
    clip.pcmInterleaved.resize(static_cast<size_t>(frames) * 2u);
    constexpr float kInv32768 = 1.0f / 32768.0f;
    if (channels == 1) {
        for (int i = 0; i < frames; ++i) {
            const float v = static_cast<float>(pcm16[i]) * kInv32768;
            clip.pcmInterleaved[static_cast<size_t>(i) * 2u] = v;
            clip.pcmInterleaved[static_cast<size_t>(i) * 2u + 1u] = v;
        }
    } else {
        for (int i = 0; i < frames; ++i) {
            clip.pcmInterleaved[static_cast<size_t>(i) * 2u] =
                static_cast<float>(pcm16[i * channels]) * kInv32768;
            clip.pcmInterleaved[static_cast<size_t>(i) * 2u + 1u] =
                static_cast<float>(pcm16[i * channels + 1]) * kInv32768;
        }
    }
    std::free(pcm16);

    mixer_->RegisterClip(soundName, std::move(clip));
    decoded_.insert(soundName);
    return true;
}

void AudioAssetManager::PlaySfx(const std::string& soundName, float volumeScale, uint32_t minIntervalMs) {
    if (!mixer_ || soundName.empty()) return;
    if (!EnsureDecoded(soundName)) return;
    auto it = tracks_.find(soundName);
    const float baseVol = (it != tracks_.end()) ? it->second.volume : 1.0f;
    mixer_->PlaySfx(soundName, baseVol * volumeScale, minIntervalMs);
}

void AudioAssetManager::PlayBgm(const std::string& musicName, float volumeScale, bool loop) {
    if (!mixer_ || musicName.empty()) return;
    if (currentBgm_ == musicName) return;
    if (!EnsureDecoded(musicName)) return;
    auto it = tracks_.find(musicName);
    const float baseVol = (it != tracks_.end()) ? it->second.volume : 1.0f;
    mixer_->PlayBgm(musicName, baseVol * volumeScale, loop);
    currentBgm_ = musicName;
}

void AudioAssetManager::StopBgm() {
    if (mixer_) {
        mixer_->StopBgm();
    }
    currentBgm_.clear();
}

void AudioAssetManager::SetBgmVolume(float volume) {
    if (mixer_) mixer_->SetBgmVolume(volume);
}

float AudioAssetManager::GetBgmVolume() const {
    return mixer_ ? mixer_->GetBgmVolume() : 0.85f;
}

void AudioAssetManager::SetSfxVolume(float volume) {
    if (mixer_) mixer_->SetSfxVolume(volume);
}

float AudioAssetManager::GetSfxVolume() const {
    return mixer_ ? mixer_->GetSfxVolume() : 0.85f;
}

void AudioAssetManager::SetMuted(bool muted) {
    if (mixer_) mixer_->SetMuted(muted);
}

bool AudioAssetManager::IsMuted() const {
    return mixer_ ? mixer_->IsMuted() : false;
}

} // namespace fvm
