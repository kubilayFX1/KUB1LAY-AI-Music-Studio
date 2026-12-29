#pragma once

#include <juce_audio_formats/juce_audio_formats.h>
#include <memory>
#include <string>

namespace kubilay::audio {

// Offline one-shot sample playback. Loading and rendering allocate memory and must
// never be called from a real-time audio callback.
class SamplePlayer
{
public:
    bool load(const juce::File& file, std::string& error);
    void unload();
    bool isLoaded() const noexcept { return source.getNumSamples() > 0; }
    double getSourceSampleRate() const noexcept { return sourceSampleRate; }
    int getSourceLength() const noexcept { return source.getNumSamples(); }

    // Plays the loaded sample at a MIDI pitch relative to rootNote. The output is
    // stereo; mono sources are duplicated. Velocity is normalized to 0..1.
    bool renderNote(int midiNote, int rootNote, double outputSampleRate,
                    float velocity, juce::AudioBuffer<float>& destination,
                    std::string& error) const;

private:
    juce::AudioBuffer<float> source;
    double sourceSampleRate = 0.0;
};

} // namespace kubilay::audio
