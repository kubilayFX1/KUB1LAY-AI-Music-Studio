#pragma once

#include <cstdint>
#include <string>
#include <vector>

namespace kubilay::core {

enum class TrackType { Instrument, Drums, Bass, Audio, Bus };
enum class SectionType { Intro, Verse, PreChorus, Chorus, Bridge, Drop, Breakdown, Outro, Custom };

struct TimeSignature {
    std::uint16_t numerator = 4;
    std::uint16_t denominator = 4;
};

struct Note {
    std::int64_t startTick = 0;
    std::int64_t lengthTicks = 960;
    std::uint8_t noteNumber = 60;
    std::uint8_t velocity = 100;
    std::uint8_t channel = 1;
};

struct Clip {
    std::string id;
    std::string name;
    std::int64_t startTick = 0;
    std::int64_t lengthTicks = 3840;
    std::string sourceAssetId;
    std::vector<Note> notes;
};

struct Track {
    std::string id;
    std::string name;
    TrackType type = TrackType::Instrument;
    bool muted = false;
    bool solo = false;
    float gainDb = 0.0f;
    float pan = 0.0f;
    std::vector<Clip> clips;
    // Empty routes directly to the master output; otherwise this must name a Bus track.
    std::string outputBusId;
};

struct Section {
    std::string id;
    std::string name;
    SectionType type = SectionType::Custom;
    std::int64_t startTick = 0;
    std::int64_t lengthTicks = 3840;
};

struct Asset {
    std::string id;
    std::string relativePath;
    std::string mediaType;
    std::string contentHash;
};

struct Project {
    static constexpr std::uint32_t currentSchemaVersion = 1;
    static constexpr std::uint32_t defaultPpq = 960;

    std::uint32_t schemaVersion = currentSchemaVersion;
    std::string id;
    std::string name = "Untitled Project";
    double tempoBpm = 100.0;
    float masterGainDb = 0.0f;
    TimeSignature timeSignature{};
    std::uint32_t ppq = defaultPpq;
    std::vector<Track> tracks;
    std::vector<Section> sections;
    std::vector<Asset> assets;
};

// Returns an empty string when valid, otherwise a human-readable validation error.
std::string validateProject(const Project& project);

} // namespace kubilay::core
