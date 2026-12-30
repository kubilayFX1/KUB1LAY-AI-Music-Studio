#include "AudioPlaybackBuffer.h"

#include <algorithm>
#include <cmath>
#include <limits>

namespace kubilay::audio {

bool AudioPlaybackBuffer::prepare(const juce::AudioBuffer<float>& source) noexcept
{
    stopRequested.store(true, std::memory_order_release);
    restartRequested.store(false, std::memory_order_release);
    meterResetRequested.store(false, std::memory_order_release);
    playing = false;
    position = 0;
    leadingSilenceSamples = 0;
    publishedPosition.store(0, std::memory_order_release);
    publishedPlaying.store(false, std::memory_order_release);
    publishedPeak.store(0.0f, std::memory_order_release);
    publishedRms.store(0.0f, std::memory_order_release);
    publishedRmsHold.store(0.0f, std::memory_order_release);
    publishedStereoCorrelation.store(0.0f, std::memory_order_release);
    publishedMonoCompatibilityRms.store(0.0f, std::memory_order_release);
    publishedStereoWidth.store(0.0f, std::memory_order_release);
    publishedStereoMidRms.store(0.0f, std::memory_order_release);
    publishedStereoSideRms.store(0.0f, std::memory_order_release);
    publishedPeakHold.store(0.0f, std::memory_order_release);
    for (auto& level : publishedChannelPeak)
        level.store(0.0f, std::memory_order_release);
    for (auto& level : publishedChannelPeakHold)
        level.store(0.0f, std::memory_order_release);
    for (auto& level : publishedChannelRms)
        level.store(0.0f, std::memory_order_release);
    for (auto& level : publishedChannelRmsHold)
        level.store(0.0f, std::memory_order_release);
    publishedClipping.store(false, std::memory_order_release);
    for (auto& clipped : publishedChannelClipping)
        clipped.store(false, std::memory_order_release);

    if (source.getNumChannels() <= 0 || source.getNumSamples() <= 0) {
        buffer.setSize(0, 0);
        return false;
    }

    buffer.makeCopyOf(source, true);
    return true;
}

bool AudioPlaybackBuffer::prepareResampled(const juce::AudioBuffer<float>& source,
                                           double sourceSampleRate,
                                           double targetSampleRate,
                                           int leadingSilenceSamples) noexcept
{
    if (leadingSilenceSamples < 0 || source.getNumChannels() <= 0 || source.getNumSamples() <= 0 ||
        !std::isfinite(sourceSampleRate) || !std::isfinite(targetSampleRate) ||
        sourceSampleRate <= 0.0 || targetSampleRate <= 0.0)
        return false;
    const long double scaledLength = static_cast<long double>(source.getNumSamples()) * targetSampleRate / sourceSampleRate;
    if (!std::isfinite(static_cast<double>(scaledLength)) || scaledLength < 1.0L ||
        scaledLength > static_cast<long double>(std::numeric_limits<int>::max()))
        return false;
    const int outputSamples = static_cast<int>(std::llround(scaledLength));
    if (outputSamples <= 0) return false;
    juce::AudioBuffer<float> converted(source.getNumChannels(), outputSamples);
    const double sourceStep = sourceSampleRate / targetSampleRate;
    for (int channel = 0; channel < source.getNumChannels(); ++channel) {
        const auto* input = source.getReadPointer(channel);
        auto* output = converted.getWritePointer(channel);
        for (int i = 0; i < outputSamples; ++i) {
            const double sourcePosition = std::min(static_cast<double>(source.getNumSamples() - 1), i * sourceStep);
            const int index = static_cast<int>(sourcePosition);
            const int nextIndex = std::min(index + 1, source.getNumSamples() - 1);
            const float fraction = static_cast<float>(sourcePosition - index);
            output[i] = input[index] + (input[nextIndex] - input[index]) * fraction;
        }
    }
    if (!prepare(converted))
        return false;
    this->leadingSilenceSamples = leadingSilenceSamples;
    return true;
}

void AudioPlaybackBuffer::start() noexcept
{
    if (isPrepared()) {
        stopRequested.store(false, std::memory_order_release);
        restartRequested.store(true, std::memory_order_release);
    }
}

void AudioPlaybackBuffer::stop() noexcept
{
    stopRequested.store(true, std::memory_order_release);
}

void AudioPlaybackBuffer::process(juce::AudioBuffer<float>& output,
                                  int startSample, int numSamples) noexcept
{
    if (startSample < 0 || numSamples <= 0 ||
        startSample >= output.getNumSamples())
        return;

    const int count = juce::jmin(numSamples, output.getNumSamples() - startSample);
    for (int channel = 0; channel < output.getNumChannels(); ++channel)
        output.clear(channel, startSample, count);

    if (stopRequested.exchange(false, std::memory_order_acq_rel))
        playing = false;
    if (restartRequested.exchange(false, std::memory_order_acq_rel)) {
        position = 0;
        playing = true;
        publishedPeakHold.store(0.0f, std::memory_order_release);
        publishedRmsHold.store(0.0f, std::memory_order_release);
        for (auto& level : publishedChannelPeakHold)
            level.store(0.0f, std::memory_order_release);
        for (auto& level : publishedChannelRmsHold)
            level.store(0.0f, std::memory_order_release);
        publishedClipping.store(false, std::memory_order_release);
        for (auto& clipped : publishedChannelClipping)
            clipped.store(false, std::memory_order_release);
    }
    if (meterResetRequested.exchange(false, std::memory_order_acq_rel)) {
        publishedPeakHold.store(0.0f, std::memory_order_release);
        publishedRmsHold.store(0.0f, std::memory_order_release);
        for (auto& level : publishedChannelPeakHold)
            level.store(0.0f, std::memory_order_release);
        for (auto& level : publishedChannelRmsHold)
            level.store(0.0f, std::memory_order_release);
        publishedClipping.store(false, std::memory_order_release);
        for (auto& clipped : publishedChannelClipping)
            clipped.store(false, std::memory_order_release);
    }
    if (!playing) {
        publishedPosition.store(position, std::memory_order_release);
        publishedPlaying.store(false, std::memory_order_release);
        publishedPeak.store(0.0f, std::memory_order_release);
        publishedRms.store(0.0f, std::memory_order_release);
        publishedStereoCorrelation.store(0.0f, std::memory_order_release);
        publishedMonoCompatibilityRms.store(0.0f, std::memory_order_release);
        publishedStereoWidth.store(0.0f, std::memory_order_release);
        publishedStereoMidRms.store(0.0f, std::memory_order_release);
        publishedStereoSideRms.store(0.0f, std::memory_order_release);
        for (auto& level : publishedChannelPeak)
            level.store(0.0f, std::memory_order_release);
        for (auto& level : publishedChannelRms)
            level.store(0.0f, std::memory_order_release);
        return;
    }

    int outputOffset = 0;
    if (position < leadingSilenceSamples) {
        const int silentFrames = juce::jmin(count, leadingSilenceSamples - position);
        position += silentFrames;
        outputOffset += silentFrames;
    }
    if (outputOffset < count && position >= leadingSilenceSamples) {
        const int sourcePosition = position - leadingSilenceSamples;
        const int frames = juce::jmin(count - outputOffset, buffer.getNumSamples() - sourcePosition);
        const int sourceChannels = buffer.getNumChannels();
        const int outputChannels = output.getNumChannels();
        for (int channel = 0; channel < outputChannels; ++channel) {
            if (channel < 2) {
                const int sourceChannel = sourceChannels == 1 ? 0 : juce::jmin(channel, sourceChannels - 1);
                output.copyFrom(channel, startSample + outputOffset, buffer, sourceChannel, sourcePosition, frames);
            }
        }
        position += frames;
    }
    if (position >= leadingSilenceSamples + buffer.getNumSamples())
        playing = false;
    float peak = 0.0f;
    float channelPeaks[2] = {0.0f, 0.0f};
    double channelSumSquares[2] = {0.0, 0.0};
    std::uint64_t channelSampleCounts[2] = {0, 0};
    double sumSquares = 0.0;
    std::uint64_t sampleCount = 0;
    for (int channel = 0; channel < output.getNumChannels(); ++channel) {
        const auto* samples = output.getReadPointer(channel, startSample);
        for (int i = 0; i < count; ++i) {
            const float sample = samples[i];
            if (!std::isfinite(sample))
                continue;
            const float magnitude = std::abs(sample);
            peak = std::max(peak, magnitude);
            if (channel < 2) {
                channelPeaks[channel] = std::max(channelPeaks[channel], magnitude);
                channelSumSquares[channel] += static_cast<double>(sample) * sample;
                ++channelSampleCounts[channel];
            }
            sumSquares += static_cast<double>(sample) * sample;
            ++sampleCount;
        }
    }
    double monoSumSquares = 0.0;
    std::uint64_t monoSampleCount = 0;
    if (output.getNumChannels() >= 2) {
        const auto* leftSamples = output.getReadPointer(0, startSample);
        const auto* rightSamples = output.getReadPointer(1, startSample);
        for (int i = 0; i < count; ++i) {
            const float left = leftSamples[i];
            const float right = rightSamples[i];
            if (!std::isfinite(left) || !std::isfinite(right))
                continue;
            const double monoSample = (static_cast<double>(left) + right) * 0.5;
            monoSumSquares += monoSample * monoSample;
            ++monoSampleCount;
        }
    } else if (output.getNumChannels() == 1) {
        const auto* monoSamples = output.getReadPointer(0, startSample);
        for (int i = 0; i < count; ++i) {
            if (!std::isfinite(monoSamples[i]))
                continue;
            monoSumSquares += static_cast<double>(monoSamples[i]) * monoSamples[i];
            ++monoSampleCount;
        }
    }
    const float monoCompatibilityRms = monoSampleCount > 0
        ? static_cast<float>(std::sqrt(monoSumSquares / monoSampleCount)) : 0.0f;
    publishedMonoCompatibilityRms.store(monoCompatibilityRms, std::memory_order_release);

    float stereoCorrelation = 0.0f;
    if (output.getNumChannels() >= 2) {
        double crossSum = 0.0;
        double leftSquares = 0.0;
        double rightSquares = 0.0;
        const auto* leftSamples = output.getReadPointer(0, startSample);
        const auto* rightSamples = output.getReadPointer(1, startSample);
        for (int i = 0; i < count; ++i) {
            const float left = leftSamples[i];
            const float right = rightSamples[i];
            if (!std::isfinite(left) || !std::isfinite(right))
                continue;
            crossSum += static_cast<double>(left) * right;
            leftSquares += static_cast<double>(left) * left;
            rightSquares += static_cast<double>(right) * right;
        }
        const double denominator = std::sqrt(leftSquares * rightSquares);
        if (denominator > 1.0e-12)
            stereoCorrelation = static_cast<float>(juce::jlimit(-1.0, 1.0, crossSum / denominator));
    }
    double midSquares = 0.0;
    double sideSquares = 0.0;
    std::uint64_t stereoFrameCount = 0;
    if (output.getNumChannels() >= 2) {
        const auto* leftSamples = output.getReadPointer(0, startSample);
        const auto* rightSamples = output.getReadPointer(1, startSample);
        for (int i = 0; i < count; ++i) {
            const float left = leftSamples[i];
            const float right = rightSamples[i];
            if (!std::isfinite(left) || !std::isfinite(right))
                continue;
            const double mid = (static_cast<double>(left) + right) * 0.5;
            const double side = (static_cast<double>(left) - right) * 0.5;
            midSquares += mid * mid;
            sideSquares += side * side;
            ++stereoFrameCount;
        }
    }
    const double midRms = stereoFrameCount > 0 ? std::sqrt(midSquares / stereoFrameCount) : 0.0;
    const double sideRms = stereoFrameCount > 0 ? std::sqrt(sideSquares / stereoFrameCount) : 0.0;
    const double widthTotal = midRms + sideRms;
    const float stereoWidth = widthTotal > 1.0e-12
        ? static_cast<float>(juce::jlimit(0.0, 1.0, sideRms / widthTotal)) : 0.0f;
    publishedStereoMidRms.store(static_cast<float>(midRms), std::memory_order_release);
    publishedStereoSideRms.store(static_cast<float>(sideRms), std::memory_order_release);
    publishedStereoWidth.store(stereoWidth, std::memory_order_release);
    publishedStereoCorrelation.store(stereoCorrelation, std::memory_order_release);
    publishedPeak.store(peak, std::memory_order_release);
    const float previousPeakHold = publishedPeakHold.load(std::memory_order_relaxed);
    if (peak > previousPeakHold)
        publishedPeakHold.store(peak, std::memory_order_release);
    for (int channel = 0; channel < 2; ++channel) {
        publishedChannelPeak[(size_t)channel].store(channelPeaks[channel], std::memory_order_release);
        const float previousChannelHold =
            publishedChannelPeakHold[(size_t)channel].load(std::memory_order_relaxed);
        if (channelPeaks[channel] > previousChannelHold)
            publishedChannelPeakHold[(size_t)channel].store(channelPeaks[channel], std::memory_order_release);
        const float channelRms = channelSampleCounts[channel] > 0
            ? static_cast<float>(std::sqrt(channelSumSquares[channel] / channelSampleCounts[channel])) : 0.0f;
        publishedChannelRms[(size_t)channel].store(channelRms, std::memory_order_release);
        const float previousRmsHold =
            publishedChannelRmsHold[(size_t)channel].load(std::memory_order_relaxed);
        if (channelRms > previousRmsHold)
            publishedChannelRmsHold[(size_t)channel].store(channelRms, std::memory_order_release);
        if (channelPeaks[channel] >= 1.0f)
            publishedChannelClipping[(size_t)channel].store(true, std::memory_order_release);
    }
    if (peak >= 1.0f)
        publishedClipping.store(true, std::memory_order_release);
    const float rms = sampleCount > 0
        ? static_cast<float>(std::sqrt(sumSquares / sampleCount)) : 0.0f;
    publishedRms.store(rms, std::memory_order_release);
    const float previousRmsHold = publishedRmsHold.load(std::memory_order_relaxed);
    if (rms > previousRmsHold)
        publishedRmsHold.store(rms, std::memory_order_release);
    publishedPosition.store(position, std::memory_order_release);
    publishedPlaying.store(playing, std::memory_order_release);
    return;


}

} // namespace kubilay::audio
