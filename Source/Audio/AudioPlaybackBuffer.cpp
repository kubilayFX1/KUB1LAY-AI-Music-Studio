#include "AudioPlaybackBuffer.h"

#include <algorithm>

namespace kubilay::audio {

bool AudioPlaybackBuffer::prepare(const juce::AudioBuffer<float>& source) noexcept
{
    stopRequested.store(true, std::memory_order_release);
    restartRequested.store(false, std::memory_order_release);
    playing = false;
    position = 0;

    if (source.getNumChannels() <= 0 || source.getNumSamples() <= 0) {
        buffer.setSize(0, 0);
        return false;
    }

    buffer.makeCopyOf(source, true);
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
    if (!playing || position >= buffer.getNumSamples())
        return;

    const int frames = juce::jmin(count, buffer.getNumSamples() - position);
    const int sourceChannels = buffer.getNumChannels();
    const int outputChannels = output.getNumChannels();
    for (int channel = 0; channel < outputChannels; ++channel) {
        if (channel < 2) {
            const int sourceChannel = sourceChannels == 1 ? 0 : juce::jmin(channel, sourceChannels - 1);
            output.copyFrom(channel, startSample, buffer, sourceChannel, position, frames);
        }
    }

    position += frames;
    if (position >= buffer.getNumSamples())
        playing = false;
}

} // namespace kubilay::audio
