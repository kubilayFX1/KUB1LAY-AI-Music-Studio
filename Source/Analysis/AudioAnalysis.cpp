#include "AudioAnalysis.h"

#include <algorithm>
#include <cmath>
#include <vector>

namespace kubilay::analysis {
namespace {
constexpr int analysisFrameSize = 1024;
constexpr int analysisHopSize = 256;

float frameRms(const juce::AudioBuffer<float>& audio, int start, int count) {
    double sum = 0.0;
    const int channels = audio.getNumChannels();
    for (int channel = 0; channel < channels; ++channel) {
        const auto* data = audio.getReadPointer(channel, start);
        for (int i = 0; i < count; ++i)
            sum += static_cast<double>(data[i]) * data[i];
    }
    const auto divisor = static_cast<double>(juce::jmax(1, channels * count));
    return static_cast<float>(std::sqrt(sum / divisor));
}
}

AudioAnalysisResult analyzeAudio(const juce::AudioBuffer<float>& audio,
                                 double sampleRate,
                                 double minimumBpm,
                                 double maximumBpm) {
    AudioAnalysisResult result;
    if (audio.getNumChannels() <= 0 || audio.getNumSamples() < analysisFrameSize) {
        result.error = "Audio must contain at least 1024 samples.";
        return result;
    }
    if (!std::isfinite(sampleRate) || sampleRate < 1000.0 ||
        !std::isfinite(minimumBpm) || !std::isfinite(maximumBpm) ||
        minimumBpm < 30.0 || maximumBpm > 300.0 || minimumBpm >= maximumBpm) {
        result.error = "Invalid sample rate or BPM search range.";
        return result;
    }

    const int sampleCount = audio.getNumSamples();
    result.durationSeconds = static_cast<double>(sampleCount) / sampleRate;
    std::vector<float> envelope;
    envelope.reserve(static_cast<size_t>((sampleCount - analysisFrameSize) / analysisHopSize + 1));

    double rmsSum = 0.0;
    for (int start = 0; start + analysisFrameSize <= sampleCount; start += analysisHopSize) {
        const float rms = frameRms(audio, start, analysisFrameSize);
        if (!std::isfinite(rms)) {
            result.error = "Audio contains non-finite sample values.";
            return result;
        }
        result.peakLevel = juce::jmax(result.peakLevel, rms);
        rmsSum += rms;
        envelope.push_back(rms);
    }
    if (envelope.size() < 8) {
        result.error = "Audio is too short for tempo analysis.";
        return result;
    }
    result.averageLevel = static_cast<float>(rmsSum / static_cast<double>(envelope.size()));

    // Positive spectral-free energy changes form a lightweight onset envelope.
    // This provides a measurable baseline while a model-backed analyzer is planned.
    std::vector<double> onset(envelope.size(), 0.0);
    double onsetMean = 0.0;
    for (size_t i = 1; i < envelope.size(); ++i) {
        onset[i] = std::max(0.0, static_cast<double>(envelope[i] - envelope[i - 1]));
        onsetMean += onset[i];
    }
    onsetMean /= static_cast<double>(onset.size());
    double onsetEnergy = 0.0;
    for (auto& value : onset) {
        value = std::max(0.0, value - onsetMean * 0.25);
        onsetEnergy += value * value;
    }
    if (onsetEnergy < 1.0e-10) {
        result.error = "No clear rhythmic onsets were detected.";
        return result;
    }

    const double framesPerSecond = sampleRate / static_cast<double>(analysisHopSize);
    const int minLag = juce::jmax(1, static_cast<int>(std::floor(framesPerSecond * 60.0 / maximumBpm)));
    const int maxLag = juce::jmin(static_cast<int>(onset.size() / 2),
                                  static_cast<int>(std::ceil(framesPerSecond * 60.0 / minimumBpm)));
    double bestScore = 0.0;
    double secondScore = 0.0;
    int bestLag = 0;
    for (int lag = minLag; lag <= maxLag; ++lag) {
        double score = 0.0;
        for (size_t i = static_cast<size_t>(lag); i < onset.size(); ++i)
            score += onset[i] * onset[i - static_cast<size_t>(lag)];
        if (score > bestScore) {
            secondScore = bestScore;
            bestScore = score;
            bestLag = lag;
        } else if (score > secondScore) {
            secondScore = score;
        }
    }
    if (bestLag <= 0 || bestScore <= 0.0) {
        result.error = "Tempo autocorrelation did not find a stable pulse.";
        return result;
    }

    result.estimatedBpm = 60.0 * framesPerSecond / static_cast<double>(bestLag);
    result.bpmConfidence = juce::jlimit(0.0, 1.0,
        (bestScore - secondScore * 0.5) / (bestScore + 1.0e-12));
    result.valid = std::isfinite(result.estimatedBpm);
    if (!result.valid)
        result.error = "Tempo analysis produced an invalid result.";
    return result;
}

} // namespace kubilay::analysis
