#include "ProjectAssetIO.h"

#include <juce_cryptography/hashing/juce_SHA256.h>
#include <algorithm>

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
