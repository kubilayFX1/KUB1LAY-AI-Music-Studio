#pragma once

#include "../Core/ProjectModel.h"
#include <juce_audio_formats/juce_audio_formats.h>
#include <string>

namespace kubilay::audio {

// Render a project snapshot and encode it as 24-bit stereo PCM WAV.
bool exportWavFile(const core::Project& project,
                   double sampleRate,
                   juce::MemoryBlock& destination,
                   std::string& error);

} // namespace kubilay::audio
