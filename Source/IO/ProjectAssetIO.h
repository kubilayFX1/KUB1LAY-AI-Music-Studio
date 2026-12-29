#pragma once

#include "../Core/ProjectModel.h"
#include <juce_core/juce_core.h>
#include <string>

namespace kubilay::audio {

// Copies a WAV/MP3 reference into <project directory>/Assets and records it
// in the project model. Re-importing identical content reuses the existing asset.
bool importAudioReferenceIntoProject(const juce::File& sourceFile,
                                     const juce::File& projectDirectory,
                                     core::Project& project,
                                     std::string& assetId,
                                     std::string& error);

// Adds or updates an Arrangement audio clip linked to a persisted project asset.
bool addAudioReferenceClipToProject(core::Project& project, const std::string& assetId,
                                    const std::string& clipName, double durationSeconds,
                                    std::string& error);

// Resolves a project-relative audio asset and verifies its recorded content hash.
bool resolveProjectAudioAsset(const juce::File& projectDirectory,
                              const core::Project& project,
                              const std::string& assetId,
                              juce::File& resolvedFile,
                              std::string& error);

// Copies already-recorded project assets when a project is saved to another folder.
bool copyProjectAssets(const core::Project& project,
                       const juce::File& sourceProjectDirectory,
                       const juce::File& destinationProjectDirectory,
                       std::string& error);

} // namespace kubilay::audio
