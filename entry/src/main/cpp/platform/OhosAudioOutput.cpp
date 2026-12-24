#include "platform/OhosAudioOutput.h"
#include "platform/OhosLog.h"

namespace fvm {

OhosAudioOutput::OhosAudioOutput(AudioMixer* mixer) : mixer_(mixer) {}

OhosAudioOutput::~OhosAudioOutput() {
    Stop();
}

OH_AudioData_Callback_Result OhosAudioOutput::OnWriteData(
    OH_AudioRenderer* /*renderer*/,
    void* userData,
    void* audioData,
    int32_t audioDataSize
) {
    auto* self = static_cast<OhosAudioOutput*>(userData);
    if (!self || !self->mixer_ || !audioData || audioDataSize <= 0) {
        return AUDIO_DATA_CALLBACK_RESULT_INVALID;
    }
    const size_t frameCount = static_cast<size_t>(audioDataSize) / (AudioMixer::kChannels * sizeof(int16_t));
    self->mixer_->MixIntoS16(static_cast<int16_t*>(audioData), frameCount);
    return AUDIO_DATA_CALLBACK_RESULT_VALID;
}

bool OhosAudioOutput::Start() {
    if (renderer_) {
        Resume();
        return running_.load();
    }
    if (OH_AudioStreamBuilder_Create(&builder_, AUDIOSTREAM_TYPE_RENDERER) != AUDIOSTREAM_SUCCESS) {
        FVM_LOGE("OH_AudioStreamBuilder_Create failed");
        return false;
    }

    OH_AudioStreamBuilder_SetSamplingRate(builder_, static_cast<int32_t>(AudioMixer::kSampleRate));
    OH_AudioStreamBuilder_SetChannelCount(builder_, static_cast<int32_t>(AudioMixer::kChannels));
    OH_AudioStreamBuilder_SetSampleFormat(builder_, AUDIOSTREAM_SAMPLE_S16LE);
    OH_AudioStreamBuilder_SetEncodingType(builder_, AUDIOSTREAM_ENCODING_TYPE_RAW);
    OH_AudioStreamBuilder_SetRendererInfo(builder_, AUDIOSTREAM_USAGE_GAME);
    OH_AudioStreamBuilder_SetLatencyMode(builder_, AUDIOSTREAM_LATENCY_MODE_FAST);
    OH_AudioStreamBuilder_SetRendererWriteDataCallback(builder_, &OhosAudioOutput::OnWriteData, this);

    OH_AudioStream_Result res = OH_AudioStreamBuilder_GenerateRenderer(builder_, &renderer_);
    if (res != AUDIOSTREAM_SUCCESS || !renderer_) {
        FVM_LOGW("FAST latency renderer failed (res=%d), retrying NORMAL latency mode", static_cast<int>(res));
        OH_AudioStreamBuilder_SetLatencyMode(builder_, AUDIOSTREAM_LATENCY_MODE_NORMAL);
        res = OH_AudioStreamBuilder_GenerateRenderer(builder_, &renderer_);
    }
    if (res != AUDIOSTREAM_SUCCESS || !renderer_) {
        FVM_LOGE("OH_AudioStreamBuilder_GenerateRenderer failed: %d", static_cast<int>(res));
        OH_AudioStreamBuilder_Destroy(builder_);
        builder_ = nullptr;
        return false;
    }

    res = OH_AudioRenderer_Start(renderer_);
    if (res != AUDIOSTREAM_SUCCESS) {
        FVM_LOGE("OH_AudioRenderer_Start failed: %d", static_cast<int>(res));
        Stop();
        return false;
    }
    running_.store(true, std::memory_order_relaxed);
    FVM_LOGI("OHAudio started (48kHz stereo S16LE, game low-latency)");
    return true;
}

void OhosAudioOutput::Pause() {
    if (renderer_ && running_.load(std::memory_order_relaxed)) {
        OH_AudioRenderer_Pause(renderer_);
        running_.store(false, std::memory_order_relaxed);
    }
}

void OhosAudioOutput::Resume() {
    if (renderer_ && !running_.load(std::memory_order_relaxed)) {
        if (OH_AudioRenderer_Start(renderer_) == AUDIOSTREAM_SUCCESS) {
            running_.store(true, std::memory_order_relaxed);
        }
    }
}

void OhosAudioOutput::Stop() {
    running_.store(false, std::memory_order_relaxed);
    if (renderer_) {
        OH_AudioRenderer_Stop(renderer_);
        OH_AudioRenderer_Release(renderer_);
        renderer_ = nullptr;
    }
    if (builder_) {
        OH_AudioStreamBuilder_Destroy(builder_);
        builder_ = nullptr;
    }
}

} // namespace fvm
