#pragma once

#include <juce_audio_basics/juce_audio_basics.h>
#include <atomic>

namespace kubilay::audio {

// Prepared audio is copied before playback starts. process() is intended for an
// audio callback: it performs no file I/O, memory allocation, or locking.
// Do not call prepare() while process() may be running.
class AudioPlaybackBuffer
{
public:
    bool prepare(const juce::AudioBuffer<float>& source) noexcept;
    bool prepareResampled(const juce::AudioBuffer<float>& source,
                          double sourceSampleRate, double targetSampleRate) noexcept;
    void start() noexcept;
    void stop() noexcept;
    void process(juce::AudioBuffer<float>& output, int startSample, int numSamples) noexcept;

    bool isPrepared() const noexcept { return buffer.getNumSamples() > 0; }
    int getLengthInSamples() const noexcept { return buffer.getNumSamples(); }

private:
    juce::AudioBuffer<float> buffer;
    int position = 0; // Audio-thread owned.
    bool playing = false; // Audio-thread owned.
    std::atomic<bool> restartRequested{false};
    std::atomic<bool> stopRequested{false};
};

} // namespace kubilay::audio
