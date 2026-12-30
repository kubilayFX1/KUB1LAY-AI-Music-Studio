#include "ProjectJson.h"

#include <cmath>
#include <limits>

namespace kubilay::core {
namespace {

juce::var object() { return juce::var(new juce::DynamicObject()); }

void set(juce::var& target, const juce::Identifier& key, const juce::var& value) {
    target.getDynamicObject()->setProperty(key, value);
}

juce::var stringArray(const std::string& value) { return juce::String(value); }

juce::var noteToVar(const Note& note) {
    auto value = object();
    set(value, "startTick", juce::var(static_cast<juce::int64>(note.startTick)));
    set(value, "lengthTicks", juce::var(static_cast<juce::int64>(note.lengthTicks)));
    set(value, "noteNumber", juce::var(static_cast<int>(note.noteNumber)));
    set(value, "velocity", juce::var(static_cast<int>(note.velocity)));
    set(value, "channel", juce::var(static_cast<int>(note.channel)));
    return value;
}

juce::var clipToVar(const Clip& clip) {
    auto value = object();
    set(value, "id", stringArray(clip.id));
    set(value, "name", stringArray(clip.name));
    set(value, "startTick", juce::var(static_cast<juce::int64>(clip.startTick)));
    set(value, "lengthTicks", juce::var(static_cast<juce::int64>(clip.lengthTicks)));
    set(value, "sourceAssetId", stringArray(clip.sourceAssetId));
    juce::Array<juce::var> notes;
    for (const auto& note : clip.notes) notes.add(noteToVar(note));
    set(value, "notes", juce::var(notes));
    return value;
}

juce::var trackToVar(const Track& track) {
    auto value = object();
    set(value, "id", stringArray(track.id));
    set(value, "name", stringArray(track.name));
    set(value, "type", juce::var(static_cast<int>(track.type)));
    set(value, "muted", juce::var(track.muted));
    set(value, "solo", juce::var(track.solo));
    set(value, "gainDb", juce::var(static_cast<double>(track.gainDb)));
    set(value, "pan", juce::var(static_cast<double>(track.pan)));
    set(value, "outputBusId", stringArray(track.outputBusId));
    juce::Array<juce::var> clips;
    for (const auto& clip : track.clips) clips.add(clipToVar(clip));
    set(value, "clips", juce::var(clips));
    return value;
}

juce::var sectionToVar(const Section& section) {
    auto value = object();
    set(value, "id", stringArray(section.id));
    set(value, "name", stringArray(section.name));
    set(value, "type", juce::var(static_cast<int>(section.type)));
    set(value, "startTick", juce::var(static_cast<juce::int64>(section.startTick)));
    set(value, "lengthTicks", juce::var(static_cast<juce::int64>(section.lengthTicks)));
    return value;
}

juce::var assetToVar(const Asset& asset) {
    auto value = object();
    set(value, "id", stringArray(asset.id));
    set(value, "relativePath", stringArray(asset.relativePath));
    set(value, "mediaType", stringArray(asset.mediaType));
    set(value, "contentHash", stringArray(asset.contentHash));
    return value;
}

bool hasObjectProperty(const juce::var& value, const char* name, juce::var& out) {
    if (!value.isObject()) return false;
    auto* obj = value.getDynamicObject();
    if (obj == nullptr || !obj->hasProperty(name)) return false;
    out = obj->getProperty(name);
    return true;
}

bool readString(const juce::var& value, const char* name, std::string& out) {
    juce::var field;
    if (!hasObjectProperty(value, name, field) || !field.isString()) return false;
    out = field.toString().toStdString();
    return true;
}

bool readNumber(const juce::var& value, const char* name, double& out) {
    juce::var field;
    if (!hasObjectProperty(value, name, field) ||
        !(field.isInt() || field.isInt64() || field.isDouble())) return false;
    out = static_cast<double>(field);
    return true;
}

bool readInt64(const juce::var& value, const char* name, std::int64_t& out) {
    juce::var field;
    if (!hasObjectProperty(value, name, field)) return false;
    if (field.isInt() || field.isInt64()) {
        out = static_cast<juce::int64>(field);
        return true;
    }
    if (!field.isDouble()) return false;
    const double number = static_cast<double>(field);
    // JSON doubles cannot exactly represent every 64-bit integer. Reject values
    // outside the exact-integer range instead of silently corrupting tick positions.
    constexpr double exactIntegerLimit = 9007199254740991.0;
    if (!std::isfinite(number) || std::abs(number) > exactIntegerLimit ||
        std::trunc(number) != number) return false;
    out = static_cast<std::int64_t>(number);
    return true;
}

bool readInt(const juce::var& value, const char* name, int& out) {
    std::int64_t number = 0;
    if (!readInt64(value, name, number) ||
        number < std::numeric_limits<int>::min() || number > std::numeric_limits<int>::max()) return false;
    out = static_cast<int>(number);
    return true;
}

bool readBool(const juce::var& value, const char* name, bool& out) {
    juce::var field;
    if (!hasObjectProperty(value, name, field) || !field.isBool()) return false;
    out = static_cast<bool>(field);
    return true;
}

bool readArray(const juce::var& value, const char* name, const juce::Array<juce::var>*& out) {
    juce::var field;
    if (!hasObjectProperty(value, name, field) || !field.isArray()) return false;
    out = field.getArray();
    return out != nullptr;
}

bool parseNote(const juce::var& value, Note& note) {
    int number = 0, velocity = 0, channel = 0;
    if (!readInt64(value, "startTick", note.startTick) ||
        !readInt64(value, "lengthTicks", note.lengthTicks) ||
        !readInt(value, "noteNumber", number) ||
        !readInt(value, "velocity", velocity) ||
        !readInt(value, "channel", channel) ||
        number < 0 || number > 255 || velocity < 0 || velocity > 255 ||
        channel < 0 || channel > 255) return false;
    note.noteNumber = static_cast<std::uint8_t>(number);
    note.velocity = static_cast<std::uint8_t>(velocity);
    note.channel = static_cast<std::uint8_t>(channel);
    return true;
}

bool parseClip(const juce::var& value, Clip& clip) {
    const juce::Array<juce::var>* notes = nullptr;
    if (!readString(value, "id", clip.id) || !readString(value, "name", clip.name) ||
        !readInt64(value, "startTick", clip.startTick) ||
        !readInt64(value, "lengthTicks", clip.lengthTicks) ||
        !readString(value, "sourceAssetId", clip.sourceAssetId) ||
        !readArray(value, "notes", notes)) return false;
    for (const auto& item : *notes) {
        Note note;
        if (!parseNote(item, note)) return false;
        clip.notes.push_back(note);
    }
    return true;
}

bool parseTrack(const juce::var& value, Track& track) {
    int type = 0;
    double gain = 0.0, pan = 0.0;
    const juce::Array<juce::var>* clips = nullptr;
    if (!readString(value, "id", track.id) || !readString(value, "name", track.name) ||
        !readInt(value, "type", type) || !readBool(value, "muted", track.muted) ||
        !readBool(value, "solo", track.solo) || !readNumber(value, "gainDb", gain) ||
        !readNumber(value, "pan", pan) || !readArray(value, "clips", clips)) return false;
    juce::var outputBusField;
    if (hasObjectProperty(value, "outputBusId", outputBusField)) {
        if (!outputBusField.isString()) return false;
        track.outputBusId = outputBusField.toString().toStdString();
    } else {
        // Older schema-v1 projects had no routing field and implicitly routed to master.
        track.outputBusId.clear();
    }
    track.type = static_cast<TrackType>(type);
    track.gainDb = static_cast<float>(gain);
    track.pan = static_cast<float>(pan);
    for (const auto& item : *clips) {
        Clip clip;
        if (!parseClip(item, clip)) return false;
        track.clips.push_back(std::move(clip));
    }
    return true;
}

bool parseSection(const juce::var& value, Section& section) {
    int type = 0;
    if (!readString(value, "id", section.id) || !readString(value, "name", section.name) ||
        !readInt(value, "type", type) || !readInt64(value, "startTick", section.startTick) ||
        !readInt64(value, "lengthTicks", section.lengthTicks)) return false;
    section.type = static_cast<SectionType>(type);
    return true;
}

bool parseAsset(const juce::var& value, Asset& asset) {
    return readString(value, "id", asset.id) &&
           readString(value, "relativePath", asset.relativePath) &&
           readString(value, "mediaType", asset.mediaType) &&
           readString(value, "contentHash", asset.contentHash);
}

} // namespace

juce::String projectToJson(const Project& project) {
    auto root = object();
    set(root, "schemaVersion", juce::var(static_cast<juce::int64>(project.schemaVersion)));
    set(root, "id", stringArray(project.id));
    set(root, "name", stringArray(project.name));
    set(root, "tempoBpm", juce::var(project.tempoBpm));
    set(root, "masterGainDb", juce::var(static_cast<double>(project.masterGainDb)));
    auto meter = object();
    set(meter, "numerator", juce::var(static_cast<int>(project.timeSignature.numerator)));
    set(meter, "denominator", juce::var(static_cast<int>(project.timeSignature.denominator)));
    set(root, "timeSignature", meter);
    set(root, "ppq", juce::var(static_cast<juce::int64>(project.ppq)));

    juce::Array<juce::var> tracks, sections, assets;
    for (const auto& track : project.tracks) tracks.add(trackToVar(track));
    for (const auto& section : project.sections) sections.add(sectionToVar(section));
    for (const auto& asset : project.assets) assets.add(assetToVar(asset));
    set(root, "tracks", juce::var(tracks));
    set(root, "sections", juce::var(sections));
    set(root, "assets", juce::var(assets));
    return juce::JSON::toString(root, true);
}

bool projectFromJson(const juce::String& json, Project& destination, std::string& error) {
    juce::var root;
    auto parseResult = juce::JSON::parse(json, root);
    if (parseResult.failed()) {
        error = parseResult.getErrorMessage().toStdString();
        return false;
    }

    Project candidate;
    int schema = 0, ppq = 0, numerator = 0;
    double tempo = 0.0;
    juce::var meter;
    const juce::Array<juce::var>* tracks = nullptr;
    const juce::Array<juce::var>* sections = nullptr;
    const juce::Array<juce::var>* assets = nullptr;
    if (!readInt(root, "schemaVersion", schema) || schema < 0 ||
        !readString(root, "id", candidate.id) || !readString(root, "name", candidate.name) ||
        !readNumber(root, "tempoBpm", tempo) || !hasObjectProperty(root, "timeSignature", meter) ||
        !readInt(meter, "numerator", numerator)) {
        error = "Project JSON is missing required fields or has invalid field types.";
        return false;
    }
    int denominator = 0;
    if (!readInt(meter, "denominator", denominator) || !readInt(root, "ppq", ppq) ||
        !readArray(root, "tracks", tracks) || !readArray(root, "sections", sections) ||
        !readArray(root, "assets", assets)) {
        error = "Project JSON is missing required collections or time-signature fields.";
        return false;
    }

    candidate.schemaVersion = static_cast<std::uint32_t>(schema);
    candidate.tempoBpm = tempo;
    juce::var masterGainField;
    if (hasObjectProperty(root, "masterGainDb", masterGainField)) {
        if (!(masterGainField.isInt() || masterGainField.isInt64() || masterGainField.isDouble())) {
            error = "Project master gain has an invalid field type.";
            return false;
        }
        candidate.masterGainDb = static_cast<float>(masterGainField);
    } // Older projects default to unity master gain (0 dB).
    if (ppq < 0 || numerator < 0 || denominator < 0 || numerator > 65535 || denominator > 65535) {
        error = "Project JSON contains negative PPQ or time-signature values.";
        return false;
    }
    candidate.ppq = static_cast<std::uint32_t>(ppq);
    candidate.timeSignature.numerator = static_cast<std::uint16_t>(numerator);
    candidate.timeSignature.denominator = static_cast<std::uint16_t>(denominator);

    for (const auto& item : *tracks) {
        Track track;
        if (!parseTrack(item, track)) { error = "A track or one of its clips/notes has invalid fields."; return false; }
        candidate.tracks.push_back(std::move(track));
    }
    for (const auto& item : *sections) {
        Section section;
        if (!parseSection(item, section)) { error = "A section has invalid fields."; return false; }
        candidate.sections.push_back(std::move(section));
    }
    for (const auto& item : *assets) {
        Asset asset;
        if (!parseAsset(item, asset)) { error = "An asset has invalid fields."; return false; }
        candidate.assets.push_back(std::move(asset));
    }

    error = validateProject(candidate);
    if (!error.empty()) return false;
    destination = std::move(candidate);
    return true;
}

} // namespace kubilay::core
