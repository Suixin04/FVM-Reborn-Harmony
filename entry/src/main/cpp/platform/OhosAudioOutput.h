#pragma once

#include "engine/AudioMixer.h"

#include <atomic>
#include <ohaudio/native_audiorenderer.h>
#include <ohaudio/native_audiostreambuilder.h>

namespace fvm {

class OhosAudioOutput {
public:
    explicit OhosAudioOutput(AudioMixer* mixer);
    ~OhosAudioOutput();

    bool Start();
    void Pause();
    void Resume();
    void Stop();

    bool IsRunning() const { return running_.load(std::memory_order_relaxed); }

private:
    static OH_AudioData_Callback_Result OnWriteData(
        OH_AudioRenderer* renderer,
        void* userData,
        void* audioData,
        int32_t audioDataSize
    );

    AudioMixer* mixer_ = nullptr;
    OH_AudioStreamBuilder* builder_ = nullptr;
    OH_AudioRenderer* renderer_ = nullptr;
    std::atomic<bool> running_{false};
};

} // namespace fvm
