#pragma once

#include <juce_audio_basics/juce_audio_basics.h>
#include <string>

namespace kubilay::analysis {

struct AudioAnalysisResult {
    bool valid = false;
    double durationSeconds = 0.0;
    double estimatedBpm = 0.0;
    double bpmConfidence = 0.0;
    float peakLevel = 0.0f;
    float averageLevel = 0.0f;
    std::string error;
};

// Deterministic signal-analysis baseline. This is deliberately not labelled AI:
// learned key, chord, source and instrument models will be added behind this API.
AudioAnalysisResult analyzeAudio(const juce::AudioBuffer<float>& audio,
                                 double sampleRate,
                                 double minimumBpm = 60.0,
                                 double maximumBpm = 200.0);

} // namespace kubilay::analysis
