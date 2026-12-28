#pragma once

#include "ProjectModel.h"
#include <juce_core/juce_core.h>

namespace kubilay::core {

// Serializes a validated project as readable UTF-8 JSON.
juce::String projectToJson(const Project& project);

// Parses JSON into a temporary model, validates it, and only then replaces destination.
// On failure destination is left unchanged and error contains a readable explanation.
bool projectFromJson(const juce::String& json, Project& destination, std::string& error);

} // namespace kubilay::core
