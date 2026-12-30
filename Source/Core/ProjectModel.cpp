#include "ProjectModel.h"

#include <cmath>
#include <unordered_map>
#include <unordered_set>

namespace kubilay::core {
namespace {
bool uniqueNonEmpty(const std::string& id, std::unordered_set<std::string>& seen) {
    return !id.empty() && seen.insert(id).second;
}

bool validTrackType(TrackType type) {
    switch (type) {
        case TrackType::Instrument:
        case TrackType::Drums:
        case TrackType::Bass:
        case TrackType::Audio:
        case TrackType::Bus:
            return true;
    }
    return false;
}

bool validSectionType(SectionType type) {
    switch (type) {
        case SectionType::Intro:
        case SectionType::Verse:
        case SectionType::PreChorus:
        case SectionType::Chorus:
        case SectionType::Bridge:
        case SectionType::Drop:
        case SectionType::Breakdown:
        case SectionType::Outro:
        case SectionType::Custom:
            return true;
    }
    return false;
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
    if (!std::isfinite(project.masterGainDb) || project.masterGainDb < -60.0f || project.masterGainDb > 12.0f)
        return "Master gain must be between -60 and 12 dB.";
    if (project.timeSignature.numerator == 0 || project.timeSignature.denominator == 0)
        return "Time signature values must be greater than zero.";
    if (project.ppq == 0)
        return "PPQ must be greater than zero.";

    std::unordered_set<std::string> ids;
    std::unordered_set<std::string> assetIds;
    for (const auto& asset : project.assets) {
        if (!uniqueNonEmpty(asset.id, ids))
            return "Asset IDs must be non-empty and unique.";
        assetIds.insert(asset.id);
        if (asset.relativePath.empty())
            return "Asset paths must not be empty.";
        if (asset.relativePath.find("..") != std::string::npos)
            return "Asset paths must not escape the project directory.";
    }

    for (const auto& track : project.tracks) {
        if (!uniqueNonEmpty(track.id, ids))
            return "Track IDs must be non-empty and unique.";
        if (track.name.empty())
            return "Track names must not be empty.";
        if (!validTrackType(track.type))
            return "Track type is invalid.";
        if (!std::isfinite(track.gainDb) || track.gainDb < -120.0f || track.gainDb > 24.0f ||
            !std::isfinite(track.pan) || track.pan < -1.0f || track.pan > 1.0f)
            return "Track gain must be between -120 and 24 dB and pan between -1 and 1.";

        for (const auto& clip : track.clips) {
            if (!uniqueNonEmpty(clip.id, ids))
                return "Clip IDs must be non-empty and unique.";
            if (clip.startTick < 0 || clip.lengthTicks <= 0)
                return "Clip start must be non-negative and clip length must be positive.";
            if (!clip.sourceAssetId.empty() && assetIds.find(clip.sourceAssetId) == assetIds.end())
                return "Clip references an asset that does not exist.";

            for (const auto& note : clip.notes) {
                if (note.startTick < 0 || note.lengthTicks <= 0 ||
                    note.startTick > clip.lengthTicks ||
                    note.lengthTicks > clip.lengthTicks - note.startTick)
                    return "MIDI notes must fit entirely inside their clip.";
                if (note.noteNumber > 127 || note.velocity > 127 || note.channel == 0 || note.channel > 16)
                    return "MIDI note number/velocity must be 0-127 and channel must be 1-16.";
            }
        }
    }

    // Validate routing only after every track ID is known.
    std::unordered_map<std::string, const Track*> tracksById;
    for (const auto& track : project.tracks)
        tracksById.emplace(track.id, &track);

    for (const auto& track : project.tracks) {
        if (track.outputBusId.empty())
            continue;
        if (track.outputBusId == track.id)
            return "A track cannot route to itself.";
        const auto target = tracksById.find(track.outputBusId);
        if (target == tracksById.end())
            return "Track output references a bus that does not exist.";
        if (target->second->type != TrackType::Bus)
            return "Track output target must be a Bus track.";
    }

    // Bus-to-bus routing must form an acyclic graph.
    std::unordered_map<std::string, int> routingState;
    const auto visitBus = [&](const auto& self, const Track& track) -> bool {
        int& state = routingState[track.id];
        if (state == 1) return false;
        if (state == 2) return true;
        state = 1;
        if (!track.outputBusId.empty()) {
            const auto target = tracksById.find(track.outputBusId);
            if (target != tracksById.end() && !self(self, *target->second))
                return false;
        }
        state = 2;
        return true;
    };
    for (const auto& track : project.tracks) {
        if (!visitBus(visitBus, track))
            return "Track bus routing contains a cycle.";
    }

    for (const auto& section : project.sections) {
        if (!uniqueNonEmpty(section.id, ids))
            return "Section IDs must be non-empty and unique.";
        if (section.name.empty() || section.startTick < 0 || section.lengthTicks <= 0)
            return "Section name must be non-empty, start non-negative, and length positive.";
        if (!validSectionType(section.type))
            return "Section type is invalid.";
    }
    return {};
}
} // namespace kubilay::core
