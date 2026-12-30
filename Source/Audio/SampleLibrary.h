#pragma once

#include <juce_audio_formats/juce_audio_formats.h>
#include <cstdint>
#include <string>
#include <vector>

namespace kubilay::audio {

struct SampleAsset {
    std::string id;
    std::string name;
    std::string absolutePath;
    std::string format;
    double sampleRate = 0.0;
    double durationSeconds = 0.0;
    std::uint64_t lengthInSamples = 0;
    unsigned int channelCount = 0;
};

struct SampleScanResult {
    std::vector<SampleAsset> samples;
    std::size_t filesExamined = 0;
    std::size_t unsupportedFiles = 0;
    std::string error;
};

// Scans a user-selected folder for audio files readable by JUCE's basic formats.
// This is an explicit, offline filesystem operation and must not run on an audio callback.
SampleScanResult scanSampleLibrary(const juce::File& root,
                                   std::size_t maximumFiles = 10000);

} // namespace kubilay::audio
