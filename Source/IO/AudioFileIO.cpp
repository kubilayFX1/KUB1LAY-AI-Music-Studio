#include "AudioFileIO.h"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <memory>

namespace kubilay::audio {

bool analyzeAudioBuffer(const juce::AudioBuffer<float>& audio,
                        AudioSignalMetrics& metrics,
                        std::string& error)
{
    error.clear();
    metrics = {};
    const int channels = audio.getNumChannels();
    const int samples = audio.getNumSamples();
    if (channels <= 0 || samples <= 0) {
        error = "Cannot analyze an empty audio buffer.";
        return false;
    }

    long double sum = 0.0L;
    long double sumSquares = 0.0L;
    std::uint64_t clippedSamples = 0;
    const auto totalSamples = static_cast<std::uint64_t>(channels) *
                              static_cast<std::uint64_t>(samples);
    for (int channel = 0; channel < channels; ++channel) {
        const auto* data = audio.getReadPointer(channel);
        for (int i = 0; i < samples; ++i) {
            const float value = data[i];
            if (!std::isfinite(value)) {
                error = "Audio analysis encountered a non-finite sample.";
                metrics = {};
                return false;
            }
            const auto magnitude = std::abs(value);
            metrics.peakAmplitude = std::max(metrics.peakAmplitude, magnitude);
            sum += static_cast<long double>(value);
            sumSquares += static_cast<long double>(value) * value;
            if (magnitude >= 0.999f) ++clippedSamples;
        }
    }
    metrics.dcOffset = static_cast<double>(sum / totalSamples);
    metrics.rmsAmplitude = std::sqrt(static_cast<double>(sumSquares / totalSamples));
    metrics.clippedSampleRatio = static_cast<double>(clippedSamples) /
                                 static_cast<double>(totalSamples);
    return true;
}
bool decodeAudioFile(const juce::File& file,
                     juce::AudioBuffer<float>& destination,
                     AudioFileInfo& info,
                     std::string& error)
{
    error.clear();
    info = {};
    destination.setSize(0, 0);
    if (!file.existsAsFile()) {
        error = "Selected audio file does not exist.";
        return false;
    }

    const auto extension = file.getFileExtension().toLowerCase();
    if (extension != ".wav" && extension != ".mp3") {
        error = "Unsupported reference format. Choose WAV or MP3.";
        return false;
    }

    juce::AudioFormatManager formats;
    formats.registerBasicFormats();
    auto reader = std::unique_ptr<juce::AudioFormatReader>(formats.createReaderFor(file));
    if (reader == nullptr) {
        error = "Audio decoder could not read this file. It may be damaged or MP3 decoding may be unavailable.";
        return false;
    }

    constexpr double maximumDurationSeconds = 30.0 * 60.0;
    constexpr unsigned int maximumChannels = 8;
    if (!std::isfinite(reader->sampleRate) || reader->sampleRate < 8000.0 ||
        reader->sampleRate > 384000.0 || reader->lengthInSamples <= 0 ||
        reader->numChannels == 0 || reader->numChannels > maximumChannels) {
        error = "Audio metadata is outside supported limits (8-384 kHz, 1-8 channels).";
        return false;
    }

    const double duration = static_cast<double>(reader->lengthInSamples) / reader->sampleRate;
    if (!std::isfinite(duration) || duration <= 0.0 || duration > maximumDurationSeconds) {
        error = "Reference audio exceeds the 30-minute safety limit.";
        return false;
    }

    constexpr juce::int64 maximumDecodedSampleValues = 32LL * 1024LL * 1024LL; // 128 MiB of float PCM.
    if (reader->lengthInSamples > maximumDecodedSampleValues / static_cast<juce::int64>(reader->numChannels)) {
        error = "Decoded reference would exceed the 128 MiB memory limit.";
        return false;
    }

    const auto sampleCount = static_cast<int>(reader->lengthInSamples);
    juce::AudioBuffer<float> decoded(static_cast<int>(reader->numChannels), sampleCount);
    if (!reader->read(&decoded, 0, sampleCount, 0, true, true)) {
        error = "Audio decoder failed while reading sample data.";
        return false;
    }

    for (int channel = 0; channel < decoded.getNumChannels(); ++channel) {
        const auto* samples = decoded.getReadPointer(channel);
        for (int i = 0; i < decoded.getNumSamples(); ++i) {
            if (!std::isfinite(samples[i])) {
                error = "Decoded audio contains non-finite sample values.";
                return false;
            }
        }
    }

    info.format = extension.substring(1).toUpperCase().toStdString();
    info.sampleRate = reader->sampleRate;
    info.durationSeconds = duration;
    info.channelCount = static_cast<int>(reader->numChannels);
    info.bitsPerSample = static_cast<int>(reader->bitsPerSample);
    destination = std::move(decoded);
    return true;
}

} // namespace kubilay::audio
