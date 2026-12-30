#pragma once

#include <cstddef>
#include <string>
#include <vector>

namespace kubilay::analysis {

struct MonoAnalysisBuffer {
    std::vector<float> samples;
    double sampleRate = 0.0;
    std::size_t sourceChannelCount = 0;
};

// Prepares offline analysis audio. Near-cancelling multichannel fold-downs use
// the strongest source channel so anti-phase material remains analyzable.
bool prepareMonoAnalysisBuffer(const float* const* channelData,
                               std::size_t channelCount,
                               std::size_t frameCount,
                               double sampleRate,
                               MonoAnalysisBuffer& destination,
                               std::string& error);

} // namespace kubilay::analysis
