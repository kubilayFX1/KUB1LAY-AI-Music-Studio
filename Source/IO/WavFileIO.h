#pragma once

#include "../Core/ProjectModel.h"
#include <juce_audio_formats/juce_audio_formats.h>
#include <string>

namespace kubilay::audio {

// Render a project snapshot and encode it as 24-bit stereo PCM WAV.
// Project-relative assets are resolved against assetDirectory.
bool exportWavFile(const core::Project& project,
                   double sampleRate,
                   const juce::File& assetDirectory,
                   juce::MemoryBlock& destination,
                   std::string& error);

// Compatibility overload for projects without external assets.
bool exportWavFile(const core::Project& project,
                   double sampleRate,
                   juce::MemoryBlock& destination,
                   std::string& error);

} // namespace kubilay::audio
