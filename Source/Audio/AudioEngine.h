#pragma once

#include "../Core/ProjectModel.h"
#include <juce_audio_basics/juce_audio_basics.h>
#include <juce_core/juce_core.h>
#include <string>

namespace kubilay::audio {

// Offline renderer. Relative Asset::relativePath values are resolved against assetDirectory.
// File decoding and allocation happen here, never in a real-time audio callback.
bool renderProject(const core::Project& project,
                   double sampleRate,
                   const juce::File& assetDirectory,
                   juce::AudioBuffer<float>& destination,
                   std::string& error);

// Compatibility overload for projects without external assets. Relative paths resolve
// from the process working directory.
bool renderProject(const core::Project& project,
                   double sampleRate,
                   juce::AudioBuffer<float>& destination,
                   std::string& error);

} // namespace kubilay::audio
