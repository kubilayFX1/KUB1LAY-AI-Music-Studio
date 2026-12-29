#pragma once

#include "../Core/ProjectModel.h"
#include <juce_audio_basics/juce_audio_basics.h>
#include <string>

namespace kubilay::audio {

// Offline, deterministic renderer. It consumes a validated snapshot of the Core project;
// disk access, allocation and rendering stay outside any real-time audio callback.
bool renderProject(const core::Project& project,
                   double sampleRate,
                   juce::AudioBuffer<float>& destination,
                   std::string& error);

} // namespace kubilay::audio
