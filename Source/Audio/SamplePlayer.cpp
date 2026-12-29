#include "SamplePlayer.h"

#include <algorithm>
#include <cmath>
#include <limits>

namespace kubilay::audio {

bool SamplePlayer::load(const juce::File& file, std::string& error)
{
    error.clear();
    unload();
    if (!file.existsAsFile()) {
        error = "Sample file does not exist.";
        return false;
    }

    juce::AudioFormatManager formats;
    formats.registerBasicFormats();
    std::unique_ptr<juce::AudioFormatReader> reader(formats.createReaderFor(file));
    if (!reader) {
        error = "Sample format is not supported.";
        return false;
    }
    if (!std::isfinite(reader->sampleRate) || reader->sampleRate < 8000.0 ||
        reader->sampleRate > 384000.0 || reader->lengthInSamples == 0 ||
        reader->lengthInSamples > static_cast<juce::int64>(reader->sampleRate * 600.0) ||
        reader->lengthInSamples > std::numeric_limits<int>::max() ||
        reader->numChannels == 0) {
        error = "Sample metadata is outside the supported limits (8-384 kHz, up to 10 minutes).";
        return false;
    }

    const int channels = (int)juce::jmin((unsigned int)2, reader->numChannels);
    const int samples = (int)reader->lengthInSamples;
    juce::AudioBuffer<float> loaded(channels, samples);
    if (!reader->read(&loaded, 0, samples, 0, true, channels > 1)) {
        error = "Sample audio data could not be decoded.";
        return false;
    }

    source = std::move(loaded);
    sourceSampleRate = reader->sampleRate;
    return true;
}

void SamplePlayer::unload()
{
    source.setSize(0, 0);
    sourceSampleRate = 0.0;
}

bool SamplePlayer::renderNote(int midiNote, int rootNote, double outputSampleRate,
                              float velocity, juce::AudioBuffer<float>& destination,
                              std::string& error) const
{
    error.clear();
    if (!isLoaded() || sourceSampleRate <= 0.0) {
        error = "No sample is loaded.";
        return false;
    }
    if (midiNote < 0 || midiNote > 127 || rootNote < 0 || rootNote > 127) {
        error = "MIDI note and root note must be between 0 and 127.";
        return false;
    }
    if (!std::isfinite(outputSampleRate) || outputSampleRate < 8000.0 ||
        outputSampleRate > 384000.0 || !std::isfinite(velocity) ||
        velocity < 0.0f || velocity > 1.0f) {
        error = "Output sample rate or velocity is outside the supported range.";
        return false;
    }

    const double pitchRatio = std::pow(2.0, (midiNote - rootNote) / 12.0);
    const long double frameCount = std::ceil(
        (long double)source.getNumSamples() * outputSampleRate /
        ((long double)sourceSampleRate * pitchRatio));
    if (!std::isfinite((double)frameCount) || frameCount < 1.0L ||
        frameCount > (long double)outputSampleRate * 600.0L ||
        frameCount > (long double)std::numeric_limits<int>::max()) {
        error = "Rendered sample duration exceeds the supported limit.";
        return false;
    }

    const int outputFrames = (int)frameCount;
    destination.setSize(2, outputFrames, false, true, false);
    destination.clear();

    const double sourceStep = sourceSampleRate * pitchRatio / outputSampleRate;
    const int sourceChannels = source.getNumChannels();
    for (int i = 0; i < outputFrames; ++i) {
        const double position = (double)i * sourceStep;
        const int index0 = juce::jlimit(0, source.getNumSamples() - 1, (int)position);
        const int index1 = juce::jmin(index0 + 1, source.getNumSamples() - 1);
        const float fraction = (float)(position - std::floor(position));
        for (int channel = 0; channel < 2; ++channel) {
            const int sourceChannel = sourceChannels == 1 ? 0 : channel;
            const float a = source.getSample(sourceChannel, index0);
            const float b = source.getSample(sourceChannel, index1);
            destination.setSample(channel, i, (a + (b - a) * fraction) * velocity);
        }
    }
    return true;
}

} // namespace kubilay::audio
