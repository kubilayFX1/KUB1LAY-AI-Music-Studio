#pragma once

#include <juce_audio_basics/juce_audio_basics.h>
#include <atomic>
#include <array>
#include <cmath>

namespace kubilay::audio {

// Prepared audio is copied before playback starts. process() is intended for an
// audio callback: it performs no file I/O, memory allocation, or locking.
// Do not call prepare() while process() may be running.
class AudioPlaybackBuffer
{
public:
    bool prepare(const juce::AudioBuffer<float>& source) noexcept;
    bool prepareResampled(const juce::AudioBuffer<float>& source,
                          double sourceSampleRate, double targetSampleRate,
                          int leadingSilenceSamples = 0) noexcept;
    void start() noexcept;
    void stop() noexcept;
    void process(juce::AudioBuffer<float>& output, int startSample, int numSamples) noexcept;

    bool isPrepared() const noexcept { return buffer.getNumSamples() > 0; }
    int getLengthInSamples() const noexcept { return leadingSilenceSamples + buffer.getNumSamples(); }
    int getPositionInSamples() const noexcept { return publishedPosition.load(std::memory_order_acquire); }
    bool isPlaying() const noexcept { return publishedPlaying.load(std::memory_order_acquire); }
    float getPeakLevel() const noexcept { return publishedPeak.load(std::memory_order_acquire); }
    float getRmsLevel() const noexcept { return publishedRms.load(std::memory_order_acquire); }
    float getRmsHoldLevel() const noexcept { return publishedRmsHold.load(std::memory_order_acquire); }
    float getPeakHoldLevel() const noexcept { return publishedPeakHold.load(std::memory_order_acquire); }
    float getChannelPeakLevel(int channel) const noexcept
    {
        return channel >= 0 && channel < 2
            ? publishedChannelPeak[(size_t)channel].load(std::memory_order_acquire) : 0.0f;
    }
    float getChannelPeakHoldLevel(int channel) const noexcept
    {
        return channel >= 0 && channel < 2
            ? publishedChannelPeakHold[(size_t)channel].load(std::memory_order_acquire) : 0.0f;
    }
    float getChannelRmsLevel(int channel) const noexcept
    {
        return channel >= 0 && channel < 2
            ? publishedChannelRms[(size_t)channel].load(std::memory_order_acquire) : 0.0f;
    }
    // -1 is hard left, +1 is hard right, and 0 is centered.
    float getStereoCorrelation() const noexcept { return publishedStereoCorrelation.load(std::memory_order_acquire); }
    float getMonoCompatibilityRms() const noexcept { return publishedMonoCompatibilityRms.load(std::memory_order_acquire); }
    // 0 is mono/center-only; 1 is fully side-dominant (anti-phase).
    float getStereoWidth() const noexcept { return publishedStereoWidth.load(std::memory_order_acquire); }
    float getStereoMidRms() const noexcept { return publishedStereoMidRms.load(std::memory_order_acquire); }
    float getStereoSideRms() const noexcept { return publishedStereoSideRms.load(std::memory_order_acquire); }
    float getStereoBalance() const noexcept
    {
        const float left = getChannelRmsLevel(0);
        const float right = getChannelRmsLevel(1);
        if (!std::isfinite(left) || !std::isfinite(right))
            return 0.0f;
        const float total = left + right;
        return total > 0.000001f
            ? juce::jlimit(-1.0f, 1.0f, (right - left) / total) : 0.0f;
    }
    float getChannelRmsHoldLevel(int channel) const noexcept
    {
        return channel >= 0 && channel < 2
            ? publishedChannelRmsHold[(size_t)channel].load(std::memory_order_acquire) : 0.0f;
    }
    bool hasClipped() const noexcept { return publishedClipping.load(std::memory_order_acquire); }
    bool hasChannelClipped(int channel) const noexcept
    {
        return channel >= 0 && channel < 2
            ? publishedChannelClipping[(size_t)channel].load(std::memory_order_acquire) : false;
    }
    // Control threads request a reset; the audio callback owns meter-state writes.
    void resetPeakHoldAndClipping() noexcept
    {
        meterResetRequested.store(true, std::memory_order_release);
    }

private:
    juce::AudioBuffer<float> buffer;
    int position = 0; // Audio-thread owned, including the leading timeline silence.
    int leadingSilenceSamples = 0;
    std::atomic<int> publishedPosition{0};
    std::atomic<bool> publishedPlaying{false};
    std::atomic<float> publishedPeak{0.0f};
    std::atomic<float> publishedRms{0.0f};
    std::atomic<float> publishedRmsHold{0.0f};
    std::atomic<float> publishedStereoCorrelation{0.0f};
    std::atomic<float> publishedMonoCompatibilityRms{0.0f};
    std::atomic<float> publishedStereoWidth{0.0f};
    std::atomic<float> publishedStereoMidRms{0.0f};
    std::atomic<float> publishedStereoSideRms{0.0f};
    std::atomic<float> publishedPeakHold{0.0f};
    std::array<std::atomic<float>, 2> publishedChannelPeak{{0.0f, 0.0f}};
    std::array<std::atomic<float>, 2> publishedChannelPeakHold{{0.0f, 0.0f}};
    std::array<std::atomic<float>, 2> publishedChannelRms{{0.0f, 0.0f}};
    std::array<std::atomic<float>, 2> publishedChannelRmsHold{{0.0f, 0.0f}};
    std::atomic<bool> publishedClipping{false};
    std::array<std::atomic<bool>, 2> publishedChannelClipping{{false, false}};
    bool playing = false; // Audio-thread owned.
    std::atomic<bool> restartRequested{false};
    std::atomic<bool> stopRequested{false};
    std::atomic<bool> meterResetRequested{false};
};

} // namespace kubilay::audio
