#pragma once

#include "../Core/ProjectModel.h"
#include <juce_audio_basics/juce_audio_basics.h>

namespace kubilay::core {

// Standard MIDI File interchange. Import is transactional: destination changes only on success.
bool exportMidiFile(const Project& project, juce::MemoryBlock& output, std::string& error);
bool importMidiFile(const void* data, std::size_t size, Project& destination, std::string& error);

} // namespace kubilay::core
