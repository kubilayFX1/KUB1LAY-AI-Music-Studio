#include "AudioAnalysis.h"

#include <algorithm>
#include <cmath>
#include <limits>

namespace kubilay::analysis {

bool prepareMonoAnalysisBuffer(const float* const* channelData,
                               std::size_t channelCount,
                               std::size_t frameCount,
                               double sampleRate,
                               MonoAnalysisBuffer& destination,
                               std::string& error) {
    if (channelData == nullptr || channelCount == 0 || channelCount > 32) {
        error = "Audio analysis requires between 1 and 32 valid channels.";
        return false;
    }
    if (frameCount == 0 || !std::isfinite(sampleRate) ||
        sampleRate < 1000.0 || sampleRate > 768000.0) {
        error = "Audio analysis requires frames and a sample rate between 1000 and 768000 Hz.";
        return false;
    }

    MonoAnalysisBuffer candidate;
    candidate.samples.assign(frameCount, 0.0f);
    candidate.sampleRate = sampleRate;
    candidate.sourceChannelCount = channelCount;

    std::size_t strongestChannel = 0;
    double strongestEnergy = -1.0;
    for (std::size_t channel = 0; channel < channelCount; ++channel) {
        if (channelData[channel] == nullptr) {
            error = "Audio analysis channel data must not be null.";
            return false;
        }

        double energy = 0.0;
        for (std::size_t frame = 0; frame < frameCount; ++frame) {
            const float sample = channelData[channel][frame];
            if (!std::isfinite(sample)) {
                error = "Audio analysis input contains a non-finite sample.";
                return false;
            }
            energy += static_cast<double>(sample) * sample;
            candidate.samples[frame] += sample / static_cast<float>(channelCount);
        }
        if (energy > strongestEnergy) {
            strongestEnergy = energy;
            strongestChannel = channel;
        }
    }

    double foldedEnergy = 0.0;
    for (const float sample : candidate.samples)
        foldedEnergy += static_cast<double>(sample) * sample;

    // Avoid losing a reference track when its stereo channels cancel in mono.
    if (channelCount > 1 && strongestEnergy > 1.0e-20 &&
        foldedEnergy < strongestEnergy * 0.01) {
        std::copy(channelData[strongestChannel],
                  channelData[strongestChannel] + frameCount,
                  candidate.samples.begin());
    }

    destination = std::move(candidate);
    error.clear();
    return true;
}


bool buildAnalysisFrames(const MonoAnalysisBuffer& source,
                         std::size_t windowSize,
                         std::size_t hopSize,
                         std::vector<AnalysisFrame>& destination,
                         std::string& error) {
    if (!std::isfinite(source.sampleRate) || source.sampleRate < 1000.0 ||
        source.sampleRate > 768000.0) {
        error = "Analysis frames require a valid source sample rate.";
        return false;
    }
    if (windowSize < 2 || hopSize == 0 || windowSize > source.samples.size()) {
        error = "Analysis window must contain at least two samples and fit the source; hop size must be positive.";
        return false;
    }

    const std::size_t frameCount = 1 + (source.samples.size() - windowSize) / hopSize;
    std::vector<AnalysisFrame> candidate;
    candidate.reserve(frameCount);

    for (std::size_t frameIndex = 0; frameIndex < frameCount; ++frameIndex) {
        const std::size_t start = frameIndex * hopSize;
        double energy = 0.0;
        float peak = 0.0f;
        std::size_t crossings = 0;
        float previous = source.samples[start];

        for (std::size_t i = 0; i < windowSize; ++i) {
            const float sample = source.samples[start + i];
            if (!std::isfinite(sample)) {
                error = "Analysis source contains a non-finite sample.";
                return false;
            }
            energy += static_cast<double>(sample) * sample;
            peak = std::max(peak, std::abs(sample));
            if (i > 0 && ((previous < 0.0f && sample >= 0.0f) ||
                          (previous > 0.0f && sample <= 0.0f)))
                ++crossings;
            previous = sample;
        }

        AnalysisFrame frame;
        frame.startSample = start;
        frame.startTimeSeconds = static_cast<double>(start) / source.sampleRate;
        frame.rms = static_cast<float>(std::sqrt(energy / static_cast<double>(windowSize)));
        frame.peak = peak;
        frame.zeroCrossingRate = static_cast<float>(crossings) /
                                 static_cast<float>(windowSize - 1);
        candidate.push_back(frame);
    }

    destination.swap(candidate);
    error.clear();
    return true;
}

} // namespace kubilay::analysis
