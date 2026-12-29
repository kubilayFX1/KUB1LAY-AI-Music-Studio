#include "ProjectAssetIO.h"

#include <juce_cryptography/hashing/juce_SHA256.h>
#include <algorithm>
#include <cmath>
#include <iterator>
#include <limits>

namespace kubilay::audio {
namespace {

bool isSafeRelativePath(const std::string& path)
{
    if (path.empty() || path.find("..") != std::string::npos ||
        path.front() == '/' || path.front() == '\\' ||
        path.find(':') != std::string::npos)
        return false;
    return true;
}

juce::String hashFile(const juce::File& file)
{
    return juce::SHA256(file).toHexString();
}

bool copyFileSafely(const juce::File& source, const juce::File& destination,
                    std::string& error)
{
    if (!source.existsAsFile()) {
        error = "A project audio asset is missing: " + source.getFullPathName().toStdString();
        return false;
    }

    if (source == destination)
        return true;

    if (destination.existsAsFile()) {
        error = "The destination already contains a different file: " +
                destination.getFullPathName().toStdString();
        return false;
    }

    if (!destination.getParentDirectory().createDirectory()) {
        error = "Could not create the project Assets directory.";
        return false;
    }

    const auto temporary = destination.getSiblingFile(
        destination.getFileName() + ".tmp-" + juce::Uuid().toString());
    if (!source.copyFileTo(temporary)) {
        error = "Could not copy audio asset into the project.";
        return false;
    }

    if (!temporary.moveFileTo(destination)) {
        temporary.deleteFile();
        error = "Could not finalize the copied project audio asset.";
        return false;
    }
    return true;
}

} // namespace

bool importAudioReferenceIntoProject(const juce::File& sourceFile,
                                     const juce::File& projectDirectory,
                                     core::Project& project,
                                     std::string& assetId,
                                     std::string& error)
{
    error.clear();
    assetId.clear();

    if (!sourceFile.existsAsFile()) {
        error = "Selected reference audio file does not exist.";
        return false;
    }

    const auto extension = sourceFile.getFileExtension().toLowerCase();
    if (extension != ".wav" && extension != ".mp3") {
        error = "Only WAV and MP3 reference files can be stored in a project.";
        return false;
    }

    if (projectDirectory == juce::File{} || !projectDirectory.createDirectory()) {
        error = "Could not create the project directory.";
        return false;
    }

    const auto contentHash = hashFile(sourceFile).toStdString();
    const std::string mediaType = extension == ".wav" ? "audio/wav" : "audio/mpeg";

    for (const auto& asset : project.assets) {
        if (asset.contentHash != contentHash || asset.mediaType != mediaType)
            continue;
        if (!isSafeRelativePath(asset.relativePath)) {
            error = "The existing project asset has an unsafe relative path.";
            return false;
        }

        const auto destination = projectDirectory.getChildFile(asset.relativePath);
        if (destination.existsAsFile()) {
            if (hashFile(destination).toStdString() != contentHash) {
                error = "An existing project asset does not match its recorded content hash.";
                return false;
            }
        } else if (!copyFileSafely(sourceFile, destination, error)) {
            return false;
        }

        assetId = asset.id;
        return true;
    }

    auto assetsDirectory = projectDirectory.getChildFile("Assets");
    if (!assetsDirectory.createDirectory()) {
        error = "Could not create the project Assets directory.";
        return false;
    }

    const auto uniqueName = juce::Uuid().toString().removeCharacters("{}") + extension;
    const auto destination = assetsDirectory.getChildFile(uniqueName);
    if (!copyFileSafely(sourceFile, destination, error))
        return false;

    core::Asset asset;
    asset.id = "audio-" + juce::Uuid().toString().removeCharacters("{}").toStdString();
    asset.relativePath = ("Assets/" + uniqueName).toStdString();
    asset.mediaType = mediaType;
    asset.contentHash = contentHash;
    assetId = asset.id;
    project.assets.push_back(std::move(asset));

    error = core::validateProject(project);
    if (!error.empty()) {
        destination.deleteFile();
        project.assets.pop_back();
        assetId.clear();
        return false;
    }
    return true;
}

bool addAudioReferenceClipToProject(core::Project& project, const std::string& assetId,
                                    const std::string& clipName, double durationSeconds,
                                    std::string& error)
{
    error.clear();
    if (assetId.empty() || !std::isfinite(durationSeconds) || durationSeconds <= 0.0) {
        error = "Audio clip requires a valid asset ID and positive duration.";
        return false;
    }

    const auto assetExists = std::any_of(project.assets.begin(), project.assets.end(),
        [&assetId](const core::Asset& asset) { return asset.id == assetId; });
    if (!assetExists) {
        error = "Audio clip cannot reference an asset that is not in the project.";
        return false;
    }

    const long double ticks = static_cast<long double>(durationSeconds) *
                              static_cast<long double>(project.tempoBpm) *
                              static_cast<long double>(project.ppq) / 60.0L;
    if (!std::isfinite(static_cast<double>(ticks)) || ticks < 1.0L ||
        ticks > static_cast<long double>(std::numeric_limits<std::int64_t>::max())) {
        error = "Audio duration is outside the supported Arrangement range.";
        return false;
    }
    const auto clipLength = static_cast<std::int64_t>(std::llround(ticks));

    auto candidate = project;
    auto track = std::find_if(candidate.tracks.begin(), candidate.tracks.end(),
        [](const core::Track& item) { return item.type == core::TrackType::Audio; });
    if (track == candidate.tracks.end()) {
        core::Track audioTrack;
        audioTrack.id = "audio-track-" +
            juce::Uuid().toString().removeCharacters("{}").toStdString();
        audioTrack.name = "REFERENCE AUDIO";
        audioTrack.type = core::TrackType::Audio;
        candidate.tracks.push_back(std::move(audioTrack));
        track = std::prev(candidate.tracks.end());
    }

    auto clip = std::find_if(track->clips.begin(), track->clips.end(),
        [&assetId](const core::Clip& item) { return item.sourceAssetId == assetId; });
    if (clip == track->clips.end()) {
        core::Clip audioClip;
        audioClip.id = "audio-clip-" +
            juce::Uuid().toString().removeCharacters("{}").toStdString();
        audioClip.name = clipName.empty() ? "Audio Reference" : clipName;
        audioClip.startTick = 0;
        audioClip.lengthTicks = clipLength;
        audioClip.sourceAssetId = assetId;
        track->clips.push_back(std::move(audioClip));
    } else {
        clip->name = clipName.empty() ? clip->name : clipName;
        clip->lengthTicks = clipLength;
        clip->startTick = 0;
    }

    error = core::validateProject(candidate);
    if (!error.empty())
        return false;
    project = std::move(candidate);
    return true;
}

bool resolveProjectAudioAsset(const juce::File& projectDirectory,
                              const core::Project& project,
                              const std::string& assetId,
                              juce::File& resolvedFile,
                              std::string& error)
{
    error.clear();
    resolvedFile = juce::File{};
    if (projectDirectory == juce::File{} || assetId.empty()) {
        error = "Project directory and audio asset ID are required.";
        return false;
    }

    const auto asset = std::find_if(project.assets.begin(), project.assets.end(),
        [&assetId](const core::Asset& item) { return item.id == assetId; });
    if (asset == project.assets.end()) {
        error = "Arrangement clip references an audio asset that is not registered in the project.";
        return false;
    }
    if (!isSafeRelativePath(asset->relativePath)) {
        error = "Project audio asset has an unsafe relative path.";
        return false;
    }

    const auto candidate = projectDirectory.getChildFile(asset->relativePath);
    if (!candidate.existsAsFile()) {
        error = "Project audio asset is missing: " + asset->relativePath;
        return false;
    }
    if (!asset->contentHash.empty() &&
        hashFile(candidate).toStdString() != asset->contentHash) {
        error = "Project audio asset failed its content hash check.";
        return false;
    }

    const auto extension = candidate.getFileExtension().toLowerCase();
    if (extension != ".wav" && extension != ".mp3") {
        error = "Project reference asset is not a supported WAV or MP3 file.";
        return false;
    }
    resolvedFile = candidate;
    return true;
}

bool copyProjectAssets(const core::Project& project,
                       const juce::File& sourceProjectDirectory,
                       const juce::File& destinationProjectDirectory,
                       std::string& error)
{
    error.clear();
    if (project.assets.empty())
        return true;
    if (destinationProjectDirectory == juce::File{} ||
        !destinationProjectDirectory.createDirectory()) {
        error = "Could not create the destination project directory.";
        return false;
    }

    for (const auto& asset : project.assets) {
        if (!isSafeRelativePath(asset.relativePath)) {
            error = "Project contains an unsafe asset path.";
            return false;
        }

        const auto destination = destinationProjectDirectory.getChildFile(asset.relativePath);
        if (destination.existsAsFile()) {
            if (!asset.contentHash.empty() &&
                hashFile(destination).toStdString() != asset.contentHash) {
                error = "Destination asset conflicts with the project's recorded content hash.";
                return false;
            }
            continue;
        }

        if (sourceProjectDirectory == juce::File{}) {
            error = "The source project directory is unknown; existing assets cannot be copied.";
            return false;
        }
        const auto source = sourceProjectDirectory.getChildFile(asset.relativePath);
        if (!asset.contentHash.empty() && source.existsAsFile() &&
            hashFile(source).toStdString() != asset.contentHash) {
            error = "Source asset does not match the project's recorded content hash.";
            return false;
        }
        if (!copyFileSafely(source, destination, error))
            return false;
    }
    return true;
}

} // namespace kubilay::audio
