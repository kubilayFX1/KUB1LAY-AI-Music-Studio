#pragma once

#include <juce_audio_formats/juce_audio_formats.h>
#include <string>

namespace kubilay::audio {

struct AudioSignalMetrics {
    float peakAmplitude = 0.0f;
    double rmsAmplitude = 0.0;
    double dcOffset = 0.0;
    double clippedSampleRatio = 0.0;
};

struct AudioFileInfo {
    std::string format;
    double sampleRate = 0.0;
    double durationSeconds = 0.0;
    int channelCount = 0;
    int bitsPerSample = 0;
};

bool analyzeAudioBuffer(const juce::AudioBuffer<float>& audio,
                        AudioSignalMetrics& metrics,
                        std::string& error);

bool decodeAudioFile(const juce::File& file,
                     juce::AudioBuffer<float>& destination,
                     AudioFileInfo& info,
                     std::string& error);

} // namespace kubilay::audio
