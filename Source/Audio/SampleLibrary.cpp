#include "SampleLibrary.h"

#include <algorithm>
#include <memory>

namespace kubilay::audio {
namespace {
std::string extensionOf(const juce::File& file)
{
    return file.getFileExtension().trimCharactersAtStart(".").toLowerCase().toStdString();
}
}

SampleScanResult scanSampleLibrary(const juce::File& root, std::size_t maximumFiles)
{
    SampleScanResult result;
    if (!root.exists() || !root.isDirectory()) {
        result.error = "Sample library folder does not exist or is not a directory.";
        return result;
    }
    if (maximumFiles == 0) {
        result.error = "Maximum scan file count must be greater than zero.";
        return result;
    }

    juce::Array<juce::File> files;
    root.findChildFiles(files, juce::File::findFiles, true);
    std::sort(files.begin(), files.end(), [](const juce::File& a, const juce::File& b) {
        return a.getFullPathName().compareIgnoreCase(b.getFullPathName()) < 0;
    });

    juce::AudioFormatManager formats;
    formats.registerBasicFormats();

    for (const auto& file : files) {
        if (result.filesExamined >= maximumFiles)
            break;
        ++result.filesExamined;

        const auto extension = extensionOf(file);
        if (extension != "wav" && extension != "wave" && extension != "aif" &&
            extension != "aiff" && extension != "flac" && extension != "ogg")
            continue;

        std::unique_ptr<juce::AudioFormatReader> reader(formats.createReaderFor(file));
        if (!reader) {
            ++result.unsupportedFiles;
            continue;
        }

        SampleAsset asset;
        asset.absolutePath = file.getFullPathName().toStdString();
        asset.name = file.getFileNameWithoutExtension().toStdString();
        asset.format = extension;
        asset.sampleRate = reader->sampleRate;
        asset.lengthInSamples = reader->lengthInSamples > 0
            ? static_cast<std::uint64_t>(reader->lengthInSamples) : 0;
        asset.channelCount = reader->numChannels;
        asset.durationSeconds = reader->sampleRate > 0.0
            ? static_cast<double>(asset.lengthInSamples) / reader->sampleRate : 0.0;
        asset.id = juce::String::toHexString(file.getFullPathName().hashCode64()).toStdString();
        result.samples.push_back(std::move(asset));
    }

    return result;
}

} // namespace kubilay::audio
