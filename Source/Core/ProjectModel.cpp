#include "ProjectModel.h"

#include <cmath>
#include <unordered_set>

namespace kubilay::core {
namespace {
bool uniqueNonEmpty(const std::string& id, std::unordered_set<std::string>& seen) {
    return !id.empty() && seen.insert(id).second;
}
}

std::string validateProject(const Project& project) {
    if (project.schemaVersion == 0 || project.schemaVersion > Project::currentSchemaVersion)
        return "Unsupported project schema version.";
    if (project.id.empty())
        return "Project ID must not be empty.";
    if (project.name.empty())
        return "Project name must not be empty.";
    if (!std::isfinite(project.tempoBpm) || project.tempoBpm < 20.0 || project.tempoBpm > 300.0)
        return "Tempo must be between 20 and 300 BPM.";
    if (project.timeSignature.numerator == 0 || project.timeSignature.denominator == 0)
        return "Time signature values must be greater than zero.";
    if (project.ppq == 0)
        return "PPQ must be greater than zero.";

    std::unordered_set<std::string> ids;
    for (const auto& asset : project.assets) {
        if (!uniqueNonEmpty(asset.id, ids))
            return "Asset IDs must be non-empty and unique.";
        if (asset.relativePath.empty())
            return "Asset paths must not be empty.";
    }
    for (const auto& track : project.tracks) {
        if (!uniqueNonEmpty(track.id, ids))
            return "Track IDs must be non-empty and unique.";
        if (track.name.empty())
            return "Track names must not be empty.";
        if (!std::isfinite(track.gainDb) || !std::isfinite(track.pan) || track.pan < -1.0f || track.pan > 1.0f)
            return "Track gain and pan must be finite; pan must be between -1 and 1.";
        for (const auto& clip : track.clips) {
            if (!uniqueNonEmpty(clip.id, ids))
                return "Clip IDs must be non-empty and unique.";
            if (clip.startTick < 0 || clip.lengthTicks <= 0)
                return "Clip start must be non-negative and clip length must be positive.";
            for (const auto& note : clip.notes) {
                if (note.startTick < 0 || note.lengthTicks <= 0)
                    return "Note start must be non-negative and note length must be positive.";
                if (note.noteNumber > 127 || note.velocity > 127 || note.channel == 0 || note.channel > 16)
                    return "MIDI note number/velocity must be 0-127 and channel must be 1-16.";
            }
        }
    }
    for (const auto& section : project.sections) {
        if (!uniqueNonEmpty(section.id, ids))
            return "Section IDs must be non-empty and unique.";
        if (section.name.empty() || section.startTick < 0 || section.lengthTicks <= 0)
            return "Section name must be non-empty, start non-negative, and length positive.";
    }
    return {};
}
} // namespace kubilay::core
