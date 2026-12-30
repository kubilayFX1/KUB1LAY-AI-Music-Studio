#include "AudioPlaybackBuffer.h"

#include <algorithm>
#include <cmath>
#include <limits>

namespace kubilay::audio {

bool AudioPlaybackBuffer::prepare(const juce::AudioBuffer<float>& source) noexcept
{
    stopRequested.store(true, std::memory_order_release);
    restartRequested.store(false, std::memory_order_release);
    playing = false;
    position = 0;
    leadingSilenceSamples = 0;
    publishedPosition.store(0, std::memory_order_release);
    publishedPlaying.store(false, std::memory_order_release);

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
    }
    if (!playing) {
        publishedPosition.store(position, std::memory_order_release);
        publishedPlaying.store(false, std::memory_order_release);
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
    publishedPosition.store(position, std::memory_order_release);
    publishedPlaying.store(playing, std::memory_order_release);
    return;


}

} // namespace kubilay::audio
