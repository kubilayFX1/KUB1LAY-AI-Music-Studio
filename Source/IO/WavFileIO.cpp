#include "WavFileIO.h"
#include "../Audio/AudioEngine.h"

namespace kubilay::audio {

bool exportWavFile(const core::Project& project,
                   double sampleRate,
                   const juce::File& assetDirectory,
                   juce::MemoryBlock& destination,
                   std::string& error)
{
    error.clear();
    juce::AudioBuffer<float> rendered;
    if (!renderProject(project, sampleRate, assetDirectory, rendered, error))
        return false;

    destination.reset();
    juce::WavAudioFormat wavFormat;
    auto output = std::make_unique<juce::MemoryOutputStream>(destination, true);
    std::unique_ptr<juce::AudioFormatWriter> writer(
        wavFormat.createWriterFor(output.release(), sampleRate, 2u, 24,
                                  juce::StringPairArray(), 0));
    if (writer == nullptr) {
        error = "WAV encoder could not be created.";
        return false;
    }

    const bool wroteAllSamples = writer->writeFromAudioSampleBuffer(
        rendered, 0, rendered.getNumSamples());
    writer.reset(); // Finalizes the WAV header before the memory block is inspected.

    if (!wroteAllSamples || destination.getSize() <= 44) {
        destination.reset();
        error = "WAV audio data could not be encoded.";
        return false;
    }

    return true;
}

bool exportWavFile(const core::Project& project,
                   double sampleRate,
                   juce::MemoryBlock& destination,
                   std::string& error)
{
    return exportWavFile(project, sampleRate, juce::File::getCurrentWorkingDirectory(),
                          destination, error);
}

} // namespace kubilay::audio
