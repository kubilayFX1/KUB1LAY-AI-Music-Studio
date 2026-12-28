#include "MidiFileIO.h"

#include <algorithm>
#include <cmath>
#include <limits>

namespace kubilay::core {
namespace {
juce::String trackName(const Track& track) { return juce::String(track.name); }

bool validTick(double tick) {
    return std::isfinite(tick) && tick >= 0.0 &&
           tick <= static_cast<double>(std::numeric_limits<std::int64_t>::max());
}
}

bool exportMidiFile(const Project& project, juce::MemoryBlock& output, std::string& error) {
    error = validateProject(project);
    if (!error.empty()) return false;

    juce::MidiFile midi;
    midi.setTicksPerQuarterNote(static_cast<int>(std::min<std::uint32_t>(
        project.ppq, static_cast<std::uint32_t>(std::numeric_limits<int>::max()))));

    juce::MidiMessageSequence tempoTrack;
    const auto microsPerQuarter = static_cast<int>(std::llround(60000000.0 / project.tempoBpm));
    tempoTrack.addEvent(juce::MidiMessage::tempoMetaEvent(microsPerQuarter), 0.0);
    midi.addTrack(tempoTrack);

    for (const auto& track : project.tracks) {
        if (track.type == TrackType::Audio || track.type == TrackType::Bus) continue;
        juce::MidiMessageSequence sequence;
        sequence.addEvent(juce::MidiMessage::textMetaEvent(0x03, trackName(track)), 0.0);
        for (const auto& clip : track.clips) {
            for (const auto& note : clip.notes) {
                const double start = static_cast<double>(clip.startTick + note.startTick);
                const double end = start + static_cast<double>(note.lengthTicks);
                sequence.addEvent(juce::MidiMessage::noteOn(
                    static_cast<int>(note.channel), static_cast<int>(note.noteNumber),
                    static_cast<juce::uint8>(note.velocity)), start);
                sequence.addEvent(juce::MidiMessage::noteOff(
                    static_cast<int>(note.channel), static_cast<int>(note.noteNumber)), end);
            }
        }
        sequence.updateMatchedPairs();
        midi.addTrack(sequence);
    }

    juce::MemoryOutputStream stream(output, false);
    if (!midi.writeTo(stream)) {
        error = "Could not write Standard MIDI File data.";
        return false;
    }
    return true;
}

bool importMidiFile(const void* data, std::size_t size, Project& destination, std::string& error) {
    if (data == nullptr || size == 0) {
        error = "MIDI input is empty.";
        return false;
    }

    juce::MemoryInputStream stream(data, size, false);
    juce::MidiFile midi;
    if (!midi.readFrom(stream) || midi.getNumTracks() == 0 ||
        midi.getTimeFormat() <= 0) {
        error = "Input is not a supported Standard MIDI File with PPQ timing.";
        return false;
    }

    Project candidate;
    candidate.id = "midi-import";
    candidate.name = "Imported MIDI";
    candidate.ppq = static_cast<std::uint32_t>(midi.getTimeFormat());
    candidate.tempoBpm = 120.0;

    // MIDI tempo events are stored on any track. Use the first valid tempo event.
    bool foundTempo = false;
    for (int trackIndex = 0; trackIndex < midi.getNumTracks() && !foundTempo; ++trackIndex) {
        const auto* sequence = midi.getTrack(trackIndex);
        if (sequence == nullptr) continue;
        for (int eventIndex = 0; eventIndex < sequence->getNumEvents(); ++eventIndex) {
            const auto* event = sequence->getEventPointer(eventIndex);
            if (event == nullptr || !event->message.isTempoMetaEvent()) continue;
            const double seconds = event->message.getTempoSecondsPerQuarterNote();
            if (std::isfinite(seconds) && seconds > 0.0) {
                candidate.tempoBpm = 60.0 / seconds;
                foundTempo = true;
                break;
            }
        }
    }

    for (int trackIndex = 0; trackIndex < midi.getNumTracks(); ++trackIndex) {
        const auto* sequence = midi.getTrack(trackIndex);
        if (sequence == nullptr) continue;
        Track track;
        track.id = "midi-track-" + std::to_string(trackIndex + 1);
        track.name = "MIDI " + std::to_string(trackIndex + 1);
        track.type = TrackType::Instrument;

        juce::String importedName;
        for (int i = 0; i < sequence->getNumEvents(); ++i) {
            const auto* event = sequence->getEventPointer(i);
            if (event != nullptr && event->message.isTrackNameEvent()) {
                importedName = event->message.getTextFromTextMetaEvent();
                break;
            }
        }
        if (importedName.isNotEmpty()) track.name = importedName.toStdString();

        Clip clip;
        clip.id = "midi-clip-" + std::to_string(trackIndex + 1);
        clip.name = track.name;
        clip.startTick = 0;
        clip.lengthTicks = 1;

        auto notes = *sequence;
        notes.updateMatchedPairs();
        std::int64_t maxTick = 1;
        for (int i = 0; i < notes.getNumEvents(); ++i) {
            const auto* event = notes.getEventPointer(i);
            if (event == nullptr || !event->message.isNoteOn()) continue;
            const auto* off = event->noteOffObject;
            if (off == nullptr) continue;
            const double startValue = event->message.getTimeStamp();
            const double endValue = off->message.getTimeStamp();
            if (!validTick(startValue) || !validTick(endValue) || endValue <= startValue) continue;
            const auto start = static_cast<std::int64_t>(std::llround(startValue));
            const auto end = static_cast<std::int64_t>(std::llround(endValue));
            if (end <= start) continue;
            const int channel = event->message.getChannel();
            const int number = event->message.getNoteNumber();
            const int velocity = event->message.getVelocity();
            if (channel < 1 || channel > 16 || number < 0 || number > 127 ||
                velocity < 0 || velocity > 127) continue;
            clip.notes.push_back(Note{start, end - start,
                static_cast<std::uint8_t>(number), static_cast<std::uint8_t>(velocity),
                static_cast<std::uint8_t>(channel)});
            maxTick = std::max(maxTick, end);
        }
        if (!clip.notes.empty()) {
            clip.lengthTicks = maxTick;
            track.clips.push_back(std::move(clip));
            candidate.tracks.push_back(std::move(track));
        }
    }

    error = validateProject(candidate);
    if (!error.empty()) return false;
    destination = std::move(candidate);
    return true;
}

} // namespace kubilay::core
