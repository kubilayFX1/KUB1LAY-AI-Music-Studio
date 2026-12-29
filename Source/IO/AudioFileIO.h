#pragma once

#include <juce_audio_formats/juce_audio_formats.h>
#include <string>

namespace kubilay::audio {

struct AudioFileInfo {
    std::string format;
    double sampleRate = 0.0;
    double durationSeconds = 0.0;
    int channelCount = 0;
    int bitsPerSample = 0;
};

bool decodeAudioFile(const juce::File& file,
                     juce::AudioBuffer<float>& destination,
                     AudioFileInfo& info,
                     std::string& error);

} // namespace kubilay::audio
