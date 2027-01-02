#include "../Source/Analysis/AudioAnalysis.h"
#include "../Source/IO/AudioFileIO.h"
#include "../Source/IO/ProjectAssetIO.h"
#include "../Source/Core/ProjectModel.h"
#include "../Source/Core/ProjectJson.h"
#include "../Source/IO/MidiFileIO.h"
#include "../Source/Audio/AudioEngine.h"
#include "../Source/Audio/AudioPlaybackBuffer.h"
#include "../Source/Audio/SampleLibrary.h"
#include "../Source/Audio/SamplePlayer.h"
#include "../Source/IO/WavFileIO.h"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <iostream>
#include <limits>
#include <string>

using namespace kubilay::core;

namespace {
int failures = 0;

void check(bool condition, const char* description) {
    if (!condition) {
        std::cerr << "FAILED: " << description << '\n';
        ++failures;
    }
}
}

int main() {
    Project project;
    project.id = "project-1";
    project.name = "First Session";

    Track melody;
    melody.id = "track-1";
    melody.name = "MELODY";
    Clip clip;
    clip.id = "clip-1";
    clip.name = "Verse idea";
    clip.lengthTicks = 480;
    clip.notes.push_back(Note{0, 480, 64, 110, 1});
    melody.clips.push_back(clip);
    project.tracks.push_back(melody);

    Section intro;
    intro.id = "section-1";
    intro.name = "Intro";
    intro.type = SectionType::Intro;
    project.sections.push_back(intro);

    check(validateProject(project).empty(), "valid project is accepted");

    auto invalid = project;
    invalid.tempoBpm = 0.0;
    check(!validateProject(invalid).empty(), "tempo below range is rejected");

    invalid = project;
    invalid.tracks[0].clips[0].notes[0].noteNumber = 128;
    check(!validateProject(invalid).empty(), "MIDI note above 127 is rejected");

    invalid = project;
    invalid.tracks[0].clips[0].lengthTicks = 0;
    check(!validateProject(invalid).empty(), "zero-length clip is rejected");

    invalid = project;
    invalid.tracks[0].clips[0].notes[0].startTick = 400;
    invalid.tracks[0].clips[0].notes[0].lengthTicks = 200;
    check(!validateProject(invalid).empty(), "note extending beyond clip is rejected");

    invalid = project;
    invalid.tracks[0].clips[0].id = invalid.tracks[0].id;
    check(!validateProject(invalid).empty(), "duplicate IDs are rejected");

    invalid = project;
    invalid.tracks[0].pan = 1.1f;
    check(!validateProject(invalid).empty(), "pan outside range is rejected");

    invalid = project;
    invalid.tracks[0].gainDb = 30.0f;
    check(!validateProject(invalid).empty(), "gain above +24 dB is rejected");

    invalid = project;
    invalid.tracks[0].clips[0].sourceAssetId = "missing-asset";
    check(!validateProject(invalid).empty(), "missing asset reference is rejected");

    invalid = project;
    invalid.tracks[0].clips[0].notes[0].lengthTicks = 0x7fffffffffffffffLL;
    check(!validateProject(invalid).empty(), "oversized note length is rejected safely");


    std::cerr << "[diag] section: JSON persistence: round-trip preserves project structure and rejects bad input atomically." << std::endl;
    // JSON persistence: round-trip preserves project structure and rejects bad input atomically.
    const auto json = projectToJson(project);
    Project restored;
    std::string jsonError;
    check(projectFromJson(json, restored, jsonError), "valid project JSON loads");
    check(validateProject(restored).empty(), "round-tripped project remains valid");
    check(restored.id == project.id && restored.name == project.name, "project identity survives round-trip");
    check(restored.tracks.size() == 1 && restored.tracks[0].clips.size() == 1,
          "track and clip structure survives round-trip");
    check(restored.tracks[0].clips[0].notes.size() == 1 &&
          restored.tracks[0].clips[0].notes[0].noteNumber == 64,
          "MIDI note data survives round-trip");
    check(restored.sections.size() == 1 && restored.timeSignature.numerator == 4 &&
          restored.timeSignature.denominator == 4 && restored.ppq == Project::defaultPpq,
          "arrangement and timing data survives round-trip");

    Project unchanged = restored;
    check(!projectFromJson("{ invalid json", restored, jsonError), "malformed JSON is rejected");
    check(restored.id == unchanged.id && restored.tracks.size() == unchanged.tracks.size(),
          "failed load leaves destination unchanged");

    auto unsupported = project;
    unsupported.schemaVersion = Project::currentSchemaVersion + 1;
    check(!projectFromJson(projectToJson(unsupported), restored, jsonError),
          "unsupported schema version is rejected");


    std::cerr << "[diag] section: Mixer state must survive project save/open, not just remain in the live UI." << std::endl;
    // Mixer state must survive project save/open, not just remain in the live UI.
    auto mixerPersistenceProject = project;
    mixerPersistenceProject.tracks[0].muted = true;
    mixerPersistenceProject.tracks[0].solo = true;
    mixerPersistenceProject.tracks[0].gainDb = -7.5f;
    mixerPersistenceProject.tracks[0].pan = 0.35f;
    mixerPersistenceProject.masterGainDb = -3.0f;
    Project mixerRestored;
    check(projectFromJson(projectToJson(mixerPersistenceProject), mixerRestored, jsonError),
          "project with mixer settings loads successfully");
    check(mixerRestored.tracks.size() == 1 &&
          mixerRestored.tracks[0].muted &&
          mixerRestored.tracks[0].solo &&
          std::abs(mixerRestored.tracks[0].gainDb + 7.5f) < 0.0001f &&
          std::abs(mixerRestored.tracks[0].pan - 0.35f) < 0.0001f &&
          std::abs(mixerRestored.masterGainDb + 3.0f) < 0.0001f,
          "track mixer settings and master gain survive project save/open");

    auto invalidMasterGain = project;
    invalidMasterGain.masterGainDb = 13.0f;
    check(!validateProject(invalidMasterGain).empty(), "master gain above +12 dB is rejected");

    auto legacyMasterGainJson = projectToJson(project);
    legacyMasterGainJson = legacyMasterGainJson.replace("    \"masterGainDb\": 0,\n", "");
    Project legacyMasterGainProject;
    check(projectFromJson(legacyMasterGainJson, legacyMasterGainProject, jsonError) &&
          legacyMasterGainProject.masterGainDb == 0.0f,
          "older project JSON without master gain defaults to 0 dB");

    std::cerr << "[diag] section: Bus routing model: only Bus tracks can receive routes, and the graph must be acyclic." << std::endl;
    // Bus routing model: only Bus tracks can receive routes, and the graph must be acyclic.
    auto routedProject = project;
    Track busTrack;
    busTrack.id = "bus-drums";
    busTrack.name = "DRUM BUS";
    busTrack.type = TrackType::Bus;
    routedProject.tracks.push_back(busTrack);
    routedProject.tracks[0].outputBusId = "bus-drums";
    check(validateProject(routedProject).empty(), "audio track can route to an existing Bus track");
    Project routedRestored;
    check(projectFromJson(projectToJson(routedProject), routedRestored, jsonError) &&
          routedRestored.tracks[0].outputBusId == "bus-drums",
          "track bus routing survives project save/open");

    auto missingBusRoute = routedProject;
    missingBusRoute.tracks[0].outputBusId = "missing-bus";
    check(!validateProject(missingBusRoute).empty(), "routing to a missing bus is rejected");
    auto nonBusRoute = routedProject;
    nonBusRoute.tracks[0].outputBusId = "track-1";
    check(!validateProject(nonBusRoute).empty(), "routing to a non-Bus track is rejected");
    auto selfRoute = routedProject;
    selfRoute.tracks[1].outputBusId = "bus-drums";
    check(!validateProject(selfRoute).empty(), "a Bus cannot route to itself");
    auto cyclicRoute = routedProject;
    Track secondBus = busTrack;
    secondBus.id = "bus-mastering";
    secondBus.name = "MASTERING BUS";
    secondBus.outputBusId = "bus-drums";
    cyclicRoute.tracks.push_back(secondBus);
    cyclicRoute.tracks[1].outputBusId = "bus-mastering";
    check(!validateProject(cyclicRoute).empty(), "cyclic Bus-to-Bus routing is rejected");

    std::cerr << "[diag] section: Older schema-v1 projects without outputBusId remain loadable and default to master." << std::endl;
    // Older schema-v1 projects without outputBusId remain loadable and default to master.
    auto legacyRoutingJson = projectToJson(project);
    legacyRoutingJson = legacyRoutingJson.replace("    \\\"outputBusId\\\": \\\"\\\",\\n", "");
    Project legacyRoutingProject;
    check(projectFromJson(legacyRoutingJson, legacyRoutingProject, jsonError) &&
          legacyRoutingProject.tracks.size() == 1 && legacyRoutingProject.tracks[0].outputBusId.empty(),
          "legacy project JSON without bus routing defaults to master output");

    std::cerr << "[diag] section: Standard MIDI File round-trip for tempo, track identity and note events." << std::endl;
    // Standard MIDI File round-trip for tempo, track identity and note events.
    juce::MemoryBlock midiBytes;
    std::string midiError;
    check(exportMidiFile(project, midiBytes, midiError), "valid project exports to Standard MIDI File");
    Project midiRestored;
    check(importMidiFile(midiBytes.getData(), midiBytes.getSize(), midiRestored, midiError),
          "Standard MIDI File imports successfully");
    check(midiRestored.tracks.size() == 1 &&
          midiRestored.tracks[0].clips.size() == 1 &&
          midiRestored.tracks[0].clips[0].notes.size() == 1,
          "MIDI track and note structure survives round-trip");
    if (!midiRestored.tracks.empty() && !midiRestored.tracks[0].clips.empty() &&
        !midiRestored.tracks[0].clips[0].notes.empty()) {
        const auto& importedNote = midiRestored.tracks[0].clips[0].notes[0];
        check(importedNote.noteNumber == 64 && importedNote.velocity == 110 &&
              importedNote.lengthTicks == 480,
              "MIDI pitch, velocity and duration survive round-trip");
    }
    Project unchangedAfterMidiFailure = midiRestored;
    check(!importMidiFile(nullptr, 0, midiRestored, midiError), "empty MIDI input is rejected");
    check(midiRestored.id == unchangedAfterMidiFailure.id &&
          midiRestored.tracks.size() == unchangedAfterMidiFailure.tracks.size(),
          "failed MIDI import leaves destination unchanged");

    std::cerr << "[diag] section: Offline audio renderer: real samples, track mute and stereo pan." << std::endl;
    // Offline audio renderer: real samples, track mute and stereo pan.
    juce::AudioBuffer<float> rendered;
    std::string audioError;
    check(kubilay::audio::renderProject(project, 8000.0, rendered, audioError),
          "valid project renders to stereo audio");
    check(rendered.getNumChannels() == 2 && rendered.getNumSamples() > 0,
          "audio render creates a non-empty stereo buffer");
    float peak = 0.0f;
    for (int ch = 0; ch < rendered.getNumChannels(); ++ch)
        for (int i = 0; i < rendered.getNumSamples(); ++i)
            peak = std::max(peak, std::abs(rendered.getSample(ch, i)));
    check(peak > 0.001f, "instrument track produces audible non-zero samples");

    auto mutedProject = project;
    mutedProject.tracks[0].muted = true;
    juce::AudioBuffer<float> mutedRender;
    check(kubilay::audio::renderProject(mutedProject, 8000.0, mutedRender, audioError),
          "muted project renders");
    float mutedPeak = 0.0f;
    for (int ch = 0; ch < mutedRender.getNumChannels(); ++ch)
        for (int i = 0; i < mutedRender.getNumSamples(); ++i)
            mutedPeak = std::max(mutedPeak, std::abs(mutedRender.getSample(ch, i)));
    check(mutedPeak < 0.000001f, "muted track contributes silence");

    auto leftProject = project;
    leftProject.tracks[0].pan = -1.0f;
    juce::AudioBuffer<float> leftRender;
    check(kubilay::audio::renderProject(leftProject, 8000.0, leftRender, audioError),
          "hard-left project renders");
    float rightPeak = 0.0f;
    for (int i = 0; i < leftRender.getNumSamples(); ++i)
        rightPeak = std::max(rightPeak, std::abs(leftRender.getSample(1, i)));
    check(rightPeak < 0.000001f, "hard-left pan removes signal from right channel");

    auto gainedProject = project;
    gainedProject.tracks[0].gainDb = 6.0f;
    juce::AudioBuffer<float> gainedRender;
    check(kubilay::audio::renderProject(gainedProject, 8000.0, gainedRender, audioError),
          "positive track gain project renders");
    float gainedPeak = 0.0f;
    for (int ch = 0; ch < gainedRender.getNumChannels(); ++ch)
        for (int i = 0; i < gainedRender.getNumSamples(); ++i)
            gainedPeak = std::max(gainedPeak, std::abs(gainedRender.getSample(ch, i)));
    check(gainedPeak > peak * 1.8f && gainedPeak < peak * 2.2f,
          "track gain applies the expected decibel amplitude multiplier");

    auto masterQuietProject = project;
    masterQuietProject.masterGainDb = -6.0f;
    juce::AudioBuffer<float> masterQuietRender;
    check(kubilay::audio::renderProject(masterQuietProject, 8000.0, masterQuietRender, audioError),
          "master gain project renders successfully");
    float masterQuietPeak = 0.0f;
    for (int ch = 0; ch < masterQuietRender.getNumChannels(); ++ch)
        for (int i = 0; i < masterQuietRender.getNumSamples(); ++i)
            masterQuietPeak = std::max(masterQuietPeak, std::abs(masterQuietRender.getSample(ch, i)));
    check(masterQuietPeak > peak * 0.49f && masterQuietPeak < peak * 0.52f,
          "master -6 dB applies the expected amplitude multiplier to the complete mix");

    auto soloProject = project;
    Track secondTrack = melody;
    secondTrack.id = "track-2";
    secondTrack.name = "SECOND";
    secondTrack.clips[0].id = "clip-2";
    secondTrack.clips[0].notes[0].noteNumber = 48;
    soloProject.tracks.push_back(secondTrack);
    soloProject.tracks[0].solo = true;
    juce::AudioBuffer<float> soloRender;
    check(kubilay::audio::renderProject(soloProject, 8000.0, soloRender, audioError),
          "solo project renders");
    auto expectedSoloProject = project;
    juce::AudioBuffer<float> expectedSoloRender;
    check(kubilay::audio::renderProject(expectedSoloProject, 8000.0, expectedSoloRender, audioError),
          "reference single-track solo render succeeds");
    bool soloMatches = soloRender.getNumSamples() == expectedSoloRender.getNumSamples();
    if (soloMatches) {
        for (int ch = 0; ch < 2 && soloMatches; ++ch)
            for (int i = 0; i < soloRender.getNumSamples(); ++i)
                if (std::abs(soloRender.getSample(ch, i) - expectedSoloRender.getSample(ch, i)) > 0.00001f) {
                    soloMatches = false;
                    break;
                }
    }
    check(soloMatches, "solo excludes every non-solo track from the rendered mix");

    auto rightProject = project;
    rightProject.tracks[0].pan = 1.0f;
    juce::AudioBuffer<float> rightRender;
    check(kubilay::audio::renderProject(rightProject, 8000.0, rightRender, audioError),
          "hard-right project renders");
    float leftPeak = 0.0f;
    for (int i = 0; i < rightRender.getNumSamples(); ++i)
        leftPeak = std::max(leftPeak, std::abs(rightRender.getSample(0, i)));
    check(leftPeak < 0.000001f, "hard-right pan removes signal from left channel");

    auto mutedSoloProject = project;
    mutedSoloProject.tracks[0].muted = true;
    mutedSoloProject.tracks[0].solo = true;
    Track audibleTrack = melody;
    audibleTrack.id = "track-audible";
    audibleTrack.name = "AUDIBLE";
    audibleTrack.clips[0].id = "clip-audible";
    audibleTrack.clips[0].notes[0].noteNumber = 48;
    mutedSoloProject.tracks.push_back(audibleTrack);
    juce::AudioBuffer<float> mutedSoloRender;
    check(kubilay::audio::renderProject(mutedSoloProject, 8000.0, mutedSoloRender, audioError),
          "muted-solo combination renders");
    auto audibleReferenceProject = project;
    audibleReferenceProject.tracks[0].clips[0].notes[0].noteNumber = 48;
    juce::AudioBuffer<float> audibleReferenceRender;
    check(kubilay::audio::renderProject(audibleReferenceProject, 8000.0, audibleReferenceRender, audioError),
          "audible reference track renders");
    bool mutedSoloMatches = mutedSoloRender.getNumSamples() == audibleReferenceRender.getNumSamples();
    if (mutedSoloMatches) {
        for (int ch = 0; ch < 2 && mutedSoloMatches; ++ch)
            for (int i = 0; i < mutedSoloRender.getNumSamples(); ++i)
                if (std::abs(mutedSoloRender.getSample(ch, i) -
                             audibleReferenceRender.getSample(ch, i)) > 0.00001f) {
                    mutedSoloMatches = false;
                    break;
                }
    }
    check(mutedSoloMatches, "a muted solo track does not silence other audible tracks");

    std::cerr << "[diag] section: Bus routing must affect rendered audio, not merely persist as project metadata." << std::endl;
    // Bus routing must affect rendered audio, not merely persist as project metadata.
    auto busRenderProject = project;
    Track renderBus;
    renderBus.id = "render-bus";
    renderBus.name = "RENDER BUS";
    renderBus.type = TrackType::Bus;
    renderBus.gainDb = 6.0f;
    busRenderProject.tracks.push_back(renderBus);
    busRenderProject.tracks[0].outputBusId = "render-bus";
    juce::AudioBuffer<float> busRender;
    check(kubilay::audio::renderProject(busRenderProject, 8000.0, busRender, audioError),
          "track routed through a Bus renders successfully");
    float busPeak = 0.0f;
    for (int ch = 0; ch < busRender.getNumChannels(); ++ch)
        for (int i = 0; i < busRender.getNumSamples(); ++i)
            busPeak = std::max(busPeak, std::abs(busRender.getSample(ch, i)));
    check(busPeak > peak * 1.35f && busPeak < peak * 1.50f,
          "Bus +6 dB gain with center pan applies the expected net +3 dB level");

    auto mutedBusProject = busRenderProject;
    mutedBusProject.tracks[1].muted = true;
    juce::AudioBuffer<float> mutedBusRender;
    check(kubilay::audio::renderProject(mutedBusProject, 8000.0, mutedBusRender, audioError),
          "muted Bus project renders successfully");
    float mutedBusPeak = 0.0f;
    for (int ch = 0; ch < mutedBusRender.getNumChannels(); ++ch)
        for (int i = 0; i < mutedBusRender.getNumSamples(); ++i)
            mutedBusPeak = std::max(mutedBusPeak, std::abs(mutedBusRender.getSample(ch, i)));
    check(mutedBusPeak < 0.000001f, "muting a Bus silences every track routed through it");

    auto hardRightBusProject = busRenderProject;
    hardRightBusProject.tracks[1].pan = 1.0f;
    juce::AudioBuffer<float> hardRightBusRender;
    check(kubilay::audio::renderProject(hardRightBusProject, 8000.0, hardRightBusRender, audioError),
          "hard-right Bus project renders successfully");
    float hardRightBusLeftPeak = 0.0f;
    for (int i = 0; i < hardRightBusRender.getNumSamples(); ++i)
        hardRightBusLeftPeak = std::max(hardRightBusLeftPeak,
                                        std::abs(hardRightBusRender.getSample(0, i)));
    check(hardRightBusLeftPeak < 0.000001f,
          "Bus hard-right pan removes routed signal from the left channel");

    auto soloBusProject = busRenderProject;
    Track directTrack = melody;
    directTrack.id = "direct-track";
    directTrack.name = "DIRECT";
    directTrack.clips[0].id = "direct-clip";
    directTrack.clips[0].notes[0].noteNumber = 48;
    soloBusProject.tracks.push_back(directTrack);
    soloBusProject.tracks[1].solo = true;
    juce::AudioBuffer<float> soloBusRender;
    check(kubilay::audio::renderProject(soloBusProject, 8000.0, soloBusRender, audioError),
          "solo Bus project renders successfully");
    juce::AudioBuffer<float> soloBusReference;
    check(kubilay::audio::renderProject(busRenderProject, 8000.0, soloBusReference, audioError),
          "Bus-only reference render succeeds");
    bool soloBusMatches = soloBusRender.getNumSamples() == soloBusReference.getNumSamples();
    if (soloBusMatches) {
        for (int ch = 0; ch < 2 && soloBusMatches; ++ch)
            for (int i = 0; i < soloBusRender.getNumSamples(); ++i)
                if (std::abs(soloBusRender.getSample(ch, i) -
                             soloBusReference.getSample(ch, i)) > 0.00001f) {
                    soloBusMatches = false;
                    break;
                }
    }
    check(soloBusMatches, "solo Bus keeps routed tracks audible and excludes direct tracks");

    std::cerr << "[diag] section: Real-time playback buffer: preparation copies samples off the callback," << std::endl;
    // Real-time playback buffer: preparation copies samples off the callback,
    // while processing copies prepared data without decoding or allocating.
    juce::AudioBuffer<float> playbackSource(2, 6);
    for (int i = 0; i < playbackSource.getNumSamples(); ++i) {
        playbackSource.setSample(0, i, 0.1f * (float)(i + 1));
        playbackSource.setSample(1, i, -0.1f * (float)(i + 1));
    }
    kubilay::audio::AudioPlaybackBuffer playbackBuffer;
    check(playbackBuffer.prepare(playbackSource) && playbackBuffer.isPrepared() &&
          playbackBuffer.getLengthInSamples() == 6,
          "playback buffer prepares a copy of a non-empty stereo source");
    playbackSource.clear();
    playbackBuffer.start();
    juce::AudioBuffer<float> playbackOutput(2, 4);
    playbackOutput.clear();
    playbackBuffer.process(playbackOutput, 0, 4);
    check(std::abs(playbackOutput.getSample(0, 0) - 0.1f) < 0.0001f &&
          std::abs(playbackOutput.getSample(1, 3) + 0.4f) < 0.0001f,
          "playback buffer outputs prepared stereo samples in order");
    check(std::abs(playbackBuffer.getPeakLevel() - 0.4f) < 0.0001f &&
          playbackBuffer.getRmsLevel() > 0.0f && playbackBuffer.getRmsLevel() < 0.4f,
          "playback buffer publishes block peak and RMS levels");
    check(std::abs(playbackBuffer.getChannelPeakLevel(0) - 0.4f) < 0.0001f &&
          std::abs(playbackBuffer.getChannelPeakLevel(1) - 0.4f) < 0.0001f,
          "stereo meter publishes independent left and right channel peaks");
    check(std::abs(playbackBuffer.getChannelRmsLevel(0) - playbackBuffer.getChannelRmsLevel(1)) < 0.0001f &&
          playbackBuffer.getChannelRmsLevel(0) > 0.0f,
          "stereo meter publishes per-channel RMS values");
    playbackBuffer.process(playbackOutput, 0, 4);
    check(std::abs(playbackOutput.getSample(0, 0) - 0.5f) < 0.0001f &&
          std::abs(playbackOutput.getSample(0, 1) - 0.6f) < 0.0001f &&
          playbackOutput.getMagnitude(2, 2) == 0.0f,
          "playback buffer outputs the final samples then silence");
    playbackBuffer.start();
    playbackBuffer.process(playbackOutput, 0, 4);
    check(std::abs(playbackOutput.getSample(0, 0) - 0.1f) < 0.0001f,
          "playback buffer restarts from the beginning");
    check(std::abs(playbackBuffer.getPeakHoldLevel() - 0.4f) < 0.0001f,
          "peak hold resets on restart and tracks the new playback peak");
    playbackBuffer.stop();
    playbackBuffer.process(playbackOutput, 0, 4);
    check(playbackOutput.getMagnitude(0, 0, 4) == 0.0f &&
          playbackOutput.getMagnitude(1, 0, 4) == 0.0f,
          "playback buffer stop command produces silence");
    check(playbackBuffer.getPeakLevel() == 0.0f && playbackBuffer.getRmsLevel() == 0.0f &&
          playbackBuffer.getChannelPeakLevel(0) == 0.0f &&
          playbackBuffer.getChannelPeakLevel(1) == 0.0f &&
          playbackBuffer.getChannelRmsLevel(0) == 0.0f &&
          playbackBuffer.getChannelRmsLevel(1) == 0.0f,
          "playback meter resets all channel peak and RMS values to silence after stop");
    check(std::abs(playbackBuffer.getPeakHoldLevel() - 0.4f) < 0.0001f,
          "peak hold retains the highest level from the current playback after stop");
    juce::AudioBuffer<float> monoPlaybackSource(1, 3);
    monoPlaybackSource.setSample(0, 0, 0.25f);
    monoPlaybackSource.setSample(0, 1, 0.5f);
    monoPlaybackSource.setSample(0, 2, 0.75f);
    check(playbackBuffer.prepare(monoPlaybackSource),
          "playback buffer accepts mono source audio");
    playbackBuffer.start();
    playbackBuffer.process(playbackOutput, 0, 4);
    check(std::abs(playbackOutput.getSample(0, 0) - 0.25f) < 0.0001f &&
          std::abs(playbackOutput.getSample(1, 2) - 0.75f) < 0.0001f &&
          playbackOutput.getMagnitude(3, 1) == 0.0f,
          "mono playback is duplicated to stereo and padded with silence");
    check(playbackBuffer.getStereoWidth() < 0.0001f,
          "mono source duplicated to stereo reports zero stereo width");
    check(std::abs(playbackBuffer.getStereoMidRms() - std::sqrt((0.25f * 0.25f + 0.5f * 0.5f + 0.75f * 0.75f) / 4.0f)) < 0.0001f &&
          playbackBuffer.getStereoSideRms() < 0.0001f,
          "mono-compatible duplicated audio reports its energy as Mid with silent Side");

    juce::AudioBuffer<float> stereoRmsSource(2, 4);
    stereoRmsSource.setSample(0, 0, 0.5f);
    stereoRmsSource.setSample(0, 1, -0.5f);
    stereoRmsSource.setSample(0, 2, 0.5f);
    stereoRmsSource.setSample(0, 3, -0.5f);
    stereoRmsSource.setSample(1, 0, 0.25f);
    stereoRmsSource.setSample(1, 1, -0.25f);
    stereoRmsSource.setSample(1, 2, 0.25f);
    stereoRmsSource.setSample(1, 3, -0.25f);
    kubilay::audio::AudioPlaybackBuffer stereoRmsBuffer;
    check(stereoRmsBuffer.prepare(stereoRmsSource), "stereo RMS test audio prepares");
    stereoRmsBuffer.start();
    juce::AudioBuffer<float> stereoRmsOutput(2, 4);
    stereoRmsBuffer.process(stereoRmsOutput, 0, 4);
    check(std::abs(stereoRmsBuffer.getChannelRmsLevel(0) - 0.5f) < 0.0001f &&
          std::abs(stereoRmsBuffer.getChannelRmsLevel(1) - 0.25f) < 0.0001f,
          "left and right RMS readings remain independent for asymmetric stereo audio");
    check(std::abs(stereoRmsBuffer.getStereoCorrelation() - 1.0f) < 0.0001f,
          "stereo correlation reports +1 for in-phase channels");
    check(std::abs(stereoRmsBuffer.getMonoCompatibilityRms() - 0.375f) < 0.0001f,
          "mono compatibility RMS preserves the averaged in-phase stereo level");
    check(std::abs(stereoRmsBuffer.getStereoWidth() - 0.25f) < 0.0001f,
          "stereo width reports the side-to-total M/S RMS ratio for asymmetric in-phase channels");
    check(std::abs(stereoRmsBuffer.getStereoMidRms() - 0.375f) < 0.0001f &&
          std::abs(stereoRmsBuffer.getStereoSideRms() - 0.125f) < 0.0001f,
          "Mid and Side RMS expose the independent center and side energy levels");
    check(std::abs(stereoRmsBuffer.getStereoBalance() + (1.0f / 3.0f)) < 0.0001f,
          "stereo balance reports a leftward offset from asymmetric channel RMS levels");
    check(std::abs(playbackBuffer.getStereoBalance()) < 0.0001f,
          "stereo balance reports center for equal left and right RMS levels");
    check(std::abs(stereoRmsBuffer.getChannelRmsHoldLevel(0) - 0.5f) < 0.0001f &&
          std::abs(stereoRmsBuffer.getChannelRmsHoldLevel(1) - 0.25f) < 0.0001f,
          "left and right RMS hold meters retain independent maximum block levels");
    juce::AudioBuffer<float> rightOnlySource(2, 4);
    rightOnlySource.clear();
    rightOnlySource.setSample(1, 0, 0.4f);
    rightOnlySource.setSample(1, 1, -0.4f);
    rightOnlySource.setSample(1, 2, 0.4f);
    rightOnlySource.setSample(1, 3, -0.4f);
    kubilay::audio::AudioPlaybackBuffer rightOnlyBalanceBuffer;
    check(rightOnlyBalanceBuffer.prepare(rightOnlySource), "right-only balance test audio prepares");
    rightOnlyBalanceBuffer.start();
    rightOnlyBalanceBuffer.process(stereoRmsOutput, 0, 4);
    check(std::abs(rightOnlyBalanceBuffer.getStereoCorrelation()) < 0.0001f,
          "stereo correlation reports zero when one channel is silent");
    check(std::abs(rightOnlyBalanceBuffer.getStereoBalance() - 1.0f) < 0.0001f,
          "stereo balance reports hard right for right-only audio");
    check(std::abs(rightOnlyBalanceBuffer.getStereoWidth() - 0.5f) < 0.0001f,
          "stereo width reports balanced mid/side energy for a single-channel signal");
    check(std::abs(rightOnlyBalanceBuffer.getStereoMidRms() - 0.2f) < 0.0001f &&
          std::abs(rightOnlyBalanceBuffer.getStereoSideRms() - 0.2f) < 0.0001f,
          "single-channel audio produces equal Mid and Side RMS levels");

    juce::AudioBuffer<float> antiPhaseSource(2, 4);
    for (int i = 0; i < 4; ++i) {
        antiPhaseSource.setSample(0, i, (i % 2 == 0) ? 0.5f : -0.5f);
        antiPhaseSource.setSample(1, i, (i % 2 == 0) ? -0.5f : 0.5f);
    }
    kubilay::audio::AudioPlaybackBuffer antiPhaseBuffer;
    check(antiPhaseBuffer.prepare(antiPhaseSource), "anti-phase stereo test audio prepares");
    antiPhaseBuffer.start();
    antiPhaseBuffer.process(stereoRmsOutput, 0, 4);
    check(std::abs(antiPhaseBuffer.getStereoCorrelation() + 1.0f) < 0.0001f,
          "stereo correlation reports -1 for fully out-of-phase channels");
    check(antiPhaseBuffer.getMonoCompatibilityRms() < 0.0001f,
          "mono compatibility RMS detects complete cancellation for anti-phase audio");
    check(std::abs(antiPhaseBuffer.getStereoWidth() - 1.0f) < 0.0001f,
          "stereo width reports fully side-dominant for anti-phase channels");
    check(antiPhaseBuffer.getStereoMidRms() < 0.0001f &&
          std::abs(antiPhaseBuffer.getStereoSideRms() - 0.5f) < 0.0001f,
          "anti-phase audio reports silent Mid and full-level Side energy");
    const float expectedMasterRms = std::sqrt((0.5f * 0.5f + 0.25f * 0.25f) / 2.0f);
    check(std::abs(stereoRmsBuffer.getRmsLevel() - expectedMasterRms) < 0.0001f &&
          std::abs(stereoRmsBuffer.getRmsHoldLevel() - expectedMasterRms) < 0.0001f,
          "master RMS and RMS hold combine stereo channels using the same sample weighting");
    stereoRmsBuffer.process(stereoRmsOutput, 0, 4);
    check(stereoRmsBuffer.getChannelRmsLevel(0) == 0.0f &&
          std::abs(stereoRmsBuffer.getChannelRmsHoldLevel(0) - 0.5f) < 0.0001f,
          "RMS hold remains visible after the live RMS level returns to silence");
    check(stereoRmsBuffer.getRmsLevel() == 0.0f &&
          std::abs(stereoRmsBuffer.getRmsHoldLevel() - expectedMasterRms) < 0.0001f,
          "master RMS hold remains visible after the live master RMS returns to silence");
    stereoRmsBuffer.resetPeakHoldAndClipping();
    check(std::abs(stereoRmsBuffer.getChannelRmsHoldLevel(0) - 0.5f) < 0.0001f,
          "RMS hold reset is deferred until the audio callback");
    stereoRmsBuffer.process(stereoRmsOutput, 0, 4);
    check(stereoRmsBuffer.getChannelRmsHoldLevel(0) == 0.0f &&
          stereoRmsBuffer.getChannelRmsHoldLevel(1) == 0.0f &&
          stereoRmsBuffer.getRmsHoldLevel() == 0.0f,
          "audio callback clears master and both channel RMS holds on manual meter reset");

    std::cerr << "[diag] section: Peak hold and clipping latch are published without callback-side allocation." << std::endl;
    // Peak hold and clipping latch are published without callback-side allocation.
    juce::AudioBuffer<float> clippingSource(2, 4);
    clippingSource.setSample(0, 0, 1.2f);
    clippingSource.setSample(1, 0, -1.1f);
    clippingSource.setSample(0, 1, 0.25f);
    clippingSource.setSample(1, 1, -0.25f);
    kubilay::audio::AudioPlaybackBuffer clippingBuffer;
    check(clippingBuffer.prepare(clippingSource), "clipping meter prepares test audio");
    clippingBuffer.start();
    juce::AudioBuffer<float> clippingOutput(2, 4);
    clippingBuffer.process(clippingOutput, 0, 2);
    check(clippingBuffer.hasClipped() &&
          std::abs(clippingBuffer.getPeakHoldLevel() - 1.2f) < 0.0001f,
          "master clipping latch and peak hold detect over-range samples");
    check(clippingBuffer.hasChannelClipped(0) && clippingBuffer.hasChannelClipped(1) &&
          !clippingBuffer.hasChannelClipped(-1) && !clippingBuffer.hasChannelClipped(2),
          "stereo clipping latches identify each over-range channel and reject invalid indices");
    check(std::abs(clippingBuffer.getChannelPeakLevel(0) - 1.2f) < 0.0001f &&
          std::abs(clippingBuffer.getChannelPeakLevel(1) - 1.1f) < 0.0001f &&
          std::abs(clippingBuffer.getChannelPeakHoldLevel(0) - 1.2f) < 0.0001f &&
          std::abs(clippingBuffer.getChannelPeakHoldLevel(1) - 1.1f) < 0.0001f,
          "stereo peak and peak-hold meters retain separate channel levels");
    clippingBuffer.stop();
    clippingBuffer.process(clippingOutput, 0, 2);
    check(clippingBuffer.hasClipped(),
          "master clipping warning remains latched after playback stops");
    clippingBuffer.resetPeakHoldAndClipping();
    check(clippingBuffer.hasClipped() && clippingBuffer.getPeakHoldLevel() >= 1.1f,
          "meter reset request leaves audio-thread-owned meter state untouched until callback");
    clippingBuffer.process(clippingOutput, 0, 2);
    check(!clippingBuffer.hasClipped() && !clippingBuffer.hasChannelClipped(0) &&
          !clippingBuffer.hasChannelClipped(1) && clippingBuffer.getPeakHoldLevel() == 0.0f &&
          clippingBuffer.getChannelPeakHoldLevel(0) == 0.0f &&
          clippingBuffer.getChannelPeakHoldLevel(1) == 0.0f &&
          clippingBuffer.getChannelRmsHoldLevel(0) == 0.0f &&
          clippingBuffer.getChannelRmsHoldLevel(1) == 0.0f,
          "audio callback applies manual reset to master and per-channel peak holds");
    clippingBuffer.start();
    clippingBuffer.process(clippingOutput, 0, 2);
    check(clippingBuffer.hasClipped() && clippingBuffer.hasChannelClipped(0) &&
          clippingBuffer.hasChannelClipped(1) && clippingBuffer.getPeakHoldLevel() >= 1.1f,
          "meter reset allows subsequent per-channel clipping events to be detected again");

    std::cerr << "[diag] section: Resampling converts source duration to the device rate without changing pitch/speed." << std::endl;
    // Resampling converts source duration to the device rate without changing pitch/speed.
    juce::AudioBuffer<float> resampleSource(1, 4);
    resampleSource.setSample(0, 0, 0.0f); resampleSource.setSample(0, 1, 1.0f);
    resampleSource.setSample(0, 2, 0.0f); resampleSource.setSample(0, 3, -1.0f);
    check(playbackBuffer.prepareResampled(resampleSource, 24000.0, 48000.0) && playbackBuffer.getLengthInSamples() == 8,
          "playback preparation resamples source audio to the device rate");
    playbackBuffer.start();
    juce::AudioBuffer<float> resampledOutput(2, 8);
    playbackBuffer.process(resampledOutput, 0, 8);
    check(std::abs(resampledOutput.getSample(0, 2) - 1.0f) < 0.0001f &&
          std::abs(resampledOutput.getSample(0, 4)) < 0.0001f &&
          std::abs(resampledOutput.getSample(0, 6) + 1.0f) < 0.0001f,
          "linear resampling preserves expected sample positions and pitch timing");
    check(!playbackBuffer.prepareResampled(resampleSource, 0.0, 48000.0),
          "playback resampling rejects an invalid source sample rate");
    check(playbackBuffer.prepareResampled(resampleSource, 24000.0, 48000.0, 3),
          "Arrangement playback prepares a clip with a timeline start offset");
    playbackBuffer.start();
    juce::AudioBuffer<float> offsetOutput(2, 10);
    playbackBuffer.process(offsetOutput, 0, 2);
    check(offsetOutput.getMagnitude(0, 0, 2) == 0.0f &&
          playbackBuffer.getPositionInSamples() == 2,
          "timeline playback outputs silence before the clip start");
    playbackBuffer.process(offsetOutput, 0, 10);
    check(std::abs(offsetOutput.getSample(0, 0)) < 0.0001f &&
          std::abs(offsetOutput.getSample(0, 1) - 0.0f) < 0.0001f &&
          std::abs(offsetOutput.getSample(0, 2) - 0.5f) < 0.0001f,
          "timeline playback begins the clip exactly after its scheduled silence");

    auto invalidAudioProject = project;
    invalidAudioProject.tempoBpm = 0.0;
    juce::AudioBuffer<float> rejectedRender;
    check(!kubilay::audio::renderProject(invalidAudioProject, 8000.0, rejectedRender, audioError),
          "audio renderer rejects invalid project data");

    std::cerr << "[diag] section: WAV export: verify a valid RIFF/WAVE container and non-empty PCM payload." << std::endl;
    // WAV export: verify a valid RIFF/WAVE container and non-empty PCM payload.
    juce::MemoryBlock wavBytes;
    std::string wavError;
    check(kubilay::audio::exportWavFile(project, 8000.0, wavBytes, wavError),
          "valid project exports to WAV");
    check(wavBytes.getSize() > 44, "WAV export contains audio data");
    if (wavBytes.getSize() >= 12) {
        const auto* wavHeader = static_cast<const char*>(wavBytes.getData());
        check(std::memcmp(wavHeader, "RIFF", 4) == 0 &&
              std::memcmp(wavHeader + 8, "WAVE", 4) == 0,
              "WAV export writes a RIFF/WAVE header");
    }


    std::cerr << "[diag] section: Sample library scan: inspect real audio files and report usable metadata." << std::endl;
    // Sample library scan: inspect real audio files and report usable metadata.
    const auto sampleFolder = juce::File::getSpecialLocation(juce::File::tempDirectory)
                                  .getChildFile("kub1lay_sample_scan_test");
    sampleFolder.deleteRecursively();
    check(sampleFolder.createDirectory(), "temporary sample library folder is created");
    const auto sampleFile = sampleFolder.getChildFile("test-kick.wav");
    {
        juce::WavAudioFormat wav;
        std::unique_ptr<juce::FileOutputStream> stream(sampleFile.createOutputStream());
        check(stream != nullptr, "sample fixture output stream is created");
        if (stream) {
            std::unique_ptr<juce::AudioFormatWriter> writer(
                wav.createWriterFor(stream.release(), 8000.0, 1u, 16,
                                   juce::StringPairArray(), 0));
            check(writer != nullptr, "sample fixture WAV writer is created");
            if (writer) {
                juce::AudioBuffer<float> fixture(1, 800);
                fixture.clear();
                for (int i = 0; i < fixture.getNumSamples(); ++i)
                    fixture.setSample(0, i, 0.2f * std::sin(2.0 * 3.141592653589793 * 110.0 * i / 8000.0));
                check(writer->writeFromAudioSampleBuffer(fixture, 0, fixture.getNumSamples()),
                      "sample fixture WAV data is written");
            }
        }
    }
    std::cerr << "[diag] section: Reference audio import: decode a real WAV file and validate metadata." << std::endl;
    // Reference audio import: decode a real WAV file and validate metadata.
    juce::AudioBuffer<float> importedReference;
    kubilay::audio::AudioFileInfo importedInfo;
    std::string importError;
    check(kubilay::audio::decodeAudioFile(sampleFile, importedReference, importedInfo, importError),
          "audio importer decodes a WAV reference file");
    check(importedInfo.channelCount == 1 && importedInfo.sampleRate == 8000.0 &&
          importedInfo.durationSeconds > 0.09 && importedInfo.durationSeconds < 0.11,
          "audio importer reports source metadata accurately");
    check(importedReference.getNumChannels() == 1 && importedReference.getNumSamples() == 800,
          "audio importer retains decoded sample data");
    std::cerr << "[diag] section: Deterministic signal diagnostics: peak, RMS, DC offset and clipping ratio." << std::endl;
    // Deterministic signal diagnostics: peak, RMS, DC offset and clipping ratio.
    juce::AudioBuffer<float> diagnosticSignal(1, 4);
    diagnosticSignal.setSample(0, 0, 1.0f);
    diagnosticSignal.setSample(0, 1, -1.0f);
    diagnosticSignal.setSample(0, 2, 0.5f);
    diagnosticSignal.setSample(0, 3, -0.5f);
    kubilay::audio::AudioSignalMetrics signalMetrics;
    std::string signalAnalysisError;
    check(kubilay::audio::analyzeAudioBuffer(diagnosticSignal, signalMetrics, signalAnalysisError),
          "signal analyzer accepts a finite non-empty buffer");
    check(std::abs(signalMetrics.peakAmplitude - 1.0f) < 0.0001f &&
          std::abs(signalMetrics.rmsAmplitude - std::sqrt(0.625)) < 0.0001 &&
          std::abs(signalMetrics.dcOffset) < 0.0001 &&
          std::abs(signalMetrics.clippedSampleRatio - 0.5) < 0.0001,
          "signal analyzer calculates peak, RMS, DC offset and clipping ratio");
    std::cerr << "[diag] section: Waveform envelope: each point preserves the minimum and maximum sample" << std::endl;
    // Waveform envelope: each point preserves the minimum and maximum sample
    // across its time bucket and all channels.
    juce::AudioBuffer<float> waveformSignal(1, 8);
    const float waveformSamples[] = {-0.5f, 0.25f, -0.1f, 0.8f, 0.4f, -0.9f, 0.2f, 0.6f};
    for (int i = 0; i < 8; ++i) waveformSignal.setSample(0, i, waveformSamples[i]);
    std::vector<kubilay::audio::AudioWaveformPoint> waveform;
    check(kubilay::audio::buildAudioWaveform(waveformSignal, 4, waveform, signalAnalysisError),
          "waveform builder accepts a finite signal");
    check(waveform.size() == 4, "waveform builder respects the requested point count");
    if (waveform.size() == 4) {
        check(std::abs(waveform[0].minimum + 0.5f) < 0.0001f &&
              std::abs(waveform[0].maximum - 0.25f) < 0.0001f &&
              std::abs(waveform[1].minimum + 0.1f) < 0.0001f &&
              std::abs(waveform[1].maximum - 0.8f) < 0.0001f,
              "waveform points preserve bucket extrema");
        check(std::abs(waveform[2].minimum + 0.9f) < 0.0001f &&
              std::abs(waveform[2].maximum - 0.4f) < 0.0001f,
              "waveform envelope captures transients between peaks");
    }
    check(kubilay::audio::buildAudioWaveform(waveformSignal, 32, waveform, signalAnalysisError) &&
          waveform.size() == 8,
          "waveform builder caps output to available samples");
    check(!kubilay::audio::buildAudioWaveform(waveformSignal, 0, waveform, signalAnalysisError) &&
          waveform.empty(),
          "waveform builder rejects a zero point limit");
    juce::AudioBuffer<float> nonFiniteWaveform(1, 2);
    nonFiniteWaveform.setSample(0, 0, 0.0f);
    nonFiniteWaveform.setSample(0, 1, std::numeric_limits<float>::quiet_NaN());
    check(!kubilay::audio::buildAudioWaveform(nonFiniteWaveform, 2, waveform, signalAnalysisError) &&
          waveform.empty(),
          "waveform builder rejects non-finite samples atomically");

    juce::AudioBuffer<float> emptyDiagnosticSignal;
    check(!kubilay::audio::analyzeAudioBuffer(emptyDiagnosticSignal, signalMetrics, signalAnalysisError),
          "signal analyzer rejects an empty buffer");


    std::cerr << "[diag] section: Project asset persistence: copy imported audio into Assets and retain a" << std::endl;
    // Project asset persistence: copy imported audio into Assets and retain a
    // stable project-relative reference that survives JSON serialization.
    const auto assetProjectFolder = juce::File::getSpecialLocation(juce::File::tempDirectory)
                                        .getChildFile("kub1lay_project_asset_test");
    const auto relocatedProjectFolder = juce::File::getSpecialLocation(juce::File::tempDirectory)
                                            .getChildFile("kub1lay_project_asset_relocated");
    std::cerr << "[diag] audio-only: before temporary project cleanup" << std::endl;
    assetProjectFolder.deleteRecursively();
    relocatedProjectFolder.deleteRecursively();
    std::cerr << "[diag] audio-only: temporary project cleanup complete" << std::endl;
    auto assetProject = project;
    std::string persistedAssetId;
    check(kubilay::audio::importAudioReferenceIntoProject(
              sampleFile, assetProjectFolder, assetProject, persistedAssetId, importError),
          "WAV reference is copied into the project Assets folder");
    check(!persistedAssetId.empty() && assetProject.assets.size() == 1,
          "persisted reference is registered as a project asset");
    check(kubilay::audio::addAudioReferenceClipToProject(
              assetProject, persistedAssetId, "test-kick", 0.1, importError),
          "persisted reference is added to the Arrangement");
    auto audioTrack = std::find_if(assetProject.tracks.begin(), assetProject.tracks.end(),
        [](const Track& item) { return item.type == TrackType::Audio; });
    check(audioTrack != assetProject.tracks.end() && audioTrack->clips.size() == 1,
          "Arrangement creates one dedicated audio track and clip");
    if (audioTrack != assetProject.tracks.end() && !audioTrack->clips.empty()) {
        check(audioTrack->clips[0].sourceAssetId == persistedAssetId &&
              audioTrack->clips[0].lengthTicks == 160,
              "Arrangement clip references the saved asset and uses the source duration");
    }
    check(kubilay::audio::addAudioReferenceClipToProject(
              assetProject, persistedAssetId, "test-kick", 0.1, importError),
          "re-adding the same audio asset to Arrangement succeeds");
    // Adding an Arrangement track can reallocate the tracks vector. Refresh
    // the iterator before using it again below; retaining the earlier iterator
    // would leave a dangling reference and cause intermittent access violations.
    audioTrack = std::find_if(assetProject.tracks.begin(), assetProject.tracks.end(),
        [](const Track& item) { return item.type == TrackType::Audio; });
    const auto deduplicatedAudioTrack = std::find_if(assetProject.tracks.begin(), assetProject.tracks.end(),
        [](const Track& item) { return item.type == TrackType::Audio; });
    check(deduplicatedAudioTrack != assetProject.tracks.end() &&
          deduplicatedAudioTrack->clips.size() == 1,
          "re-saving the same reference does not create duplicate Arrangement clips");
    if (!assetProject.assets.empty()) {
        const auto persistedFile = assetProjectFolder.getChildFile(assetProject.assets[0].relativePath);
        check(persistedFile.existsAsFile() && persistedFile.getSize() == sampleFile.getSize(),
              "project asset copy preserves the source file");
        check(assetProject.assets[0].mediaType == "audio/wav" &&
              !assetProject.assets[0].contentHash.empty(),
              "project asset records media type and content hash");

        std::string duplicateAssetId;
        check(kubilay::audio::importAudioReferenceIntoProject(
                  sampleFile, assetProjectFolder, assetProject, duplicateAssetId, importError),
              "re-importing the same reference succeeds");
        check(duplicateAssetId == persistedAssetId && assetProject.assets.size() == 1,
              "identical reference audio reuses its asset instead of duplicating it");

        Project assetRestored;
        check(projectFromJson(projectToJson(assetProject), assetRestored, jsonError),
              "project JSON stores and restores audio asset metadata");
        check(assetRestored.assets.size() == 1 &&
              assetRestored.assets[0].relativePath == assetProject.assets[0].relativePath &&
              assetRestored.assets[0].contentHash == assetProject.assets[0].contentHash,
              "audio asset identity and relative path survive project save/load");
        const auto restoredAudioTrack = std::find_if(assetRestored.tracks.begin(), assetRestored.tracks.end(),
            [](const Track& item) { return item.type == TrackType::Audio; });
        check(restoredAudioTrack != assetRestored.tracks.end() &&
              restoredAudioTrack->clips.size() == 1 &&
              restoredAudioTrack->clips[0].sourceAssetId == persistedAssetId,
              "Arrangement audio clip survives project JSON save/load");

        check(kubilay::audio::copyProjectAssets(assetProject, assetProjectFolder,
                                                relocatedProjectFolder, importError),
              "project assets copy when saving into a different project folder");
        check(relocatedProjectFolder.getChildFile(assetProject.assets[0].relativePath).existsAsFile(),
              "relocated project contains its referenced audio asset");
        juce::File resolvedAudioAsset;
        check(kubilay::audio::resolveProjectAudioAsset(
                  relocatedProjectFolder, assetRestored, persistedAssetId,
                  resolvedAudioAsset, importError),
              "reopened project resolves its audio asset from the project-relative path");
        check(resolvedAudioAsset.existsAsFile() &&
              resolvedAudioAsset.getFileName() == persistedFile.getFileName(),
              "resolved project audio points to the copied WAV asset");
        juce::AudioBuffer<float> reopenedAudio;
        kubilay::audio::AudioFileInfo reopenedInfo;
        check(kubilay::audio::decodeAudioFile(
                  resolvedAudioAsset, reopenedAudio, reopenedInfo, importError),
              "reopened project decodes its persisted WAV reference audio");
        check(reopenedAudio.getNumChannels() == 1 && reopenedAudio.getNumSamples() == 800 &&
              reopenedInfo.durationSeconds > 0.09 && reopenedInfo.durationSeconds < 0.11,
              "reopened project restores the reference audio samples and duration");
        auto corruptedAssetProject = relocatedProjectFolder.getChildFile(assetRestored.assets[0].relativePath);
        check(corruptedAssetProject.replaceWithText("corrupted audio"),
              "test can corrupt a copied project audio asset");
        juce::File rejectedResolvedAsset;
        check(!kubilay::audio::resolveProjectAudioAsset(
                  relocatedProjectFolder, assetRestored, persistedAssetId,
                  rejectedResolvedAsset, importError) &&
              importError.find("hash") != std::string::npos,
              "reopened project rejects an audio asset whose content hash changed");
    }

    std::cerr << "[diag] section: WAV export must resolve project-relative reference assets from the" << std::endl;
    // WAV export must resolve project-relative reference assets from the
    // saved project folder, not the application's working directory.
    auto audioExportProject = assetProject;
    const auto exportAudioTrack = std::find_if(audioExportProject.tracks.begin(),
        audioExportProject.tracks.end(),
        [](const Track& item) { return item.type == TrackType::Audio; });
    if (exportAudioTrack != audioExportProject.tracks.end())
        exportAudioTrack->muted = false;
    juce::MemoryBlock audioWavBytes;
    check(kubilay::audio::exportWavFile(audioExportProject, 8000.0, assetProjectFolder,
                                        audioWavBytes, importError),
          "WAV export resolves imported Arrangement audio from the project Assets folder");
    check(audioWavBytes.getSize() > 44,
          "WAV export with reference audio writes a non-empty PCM payload");

    std::cerr << "[diag] section: Use an audio-only project so existing MIDI tracks cannot contaminate" << std::endl;
    // Use an audio-only project so existing MIDI tracks cannot contaminate
    // assertions about the reference clip's start position, pan, or mute state.
    if (audioTrack != assetProject.tracks.end() && !audioTrack->clips.empty()) {
        std::cerr << "[diag] audio-only: entered block" << std::endl;
        auto audioOnlyProject = assetProject;
        std::cerr << "[diag] audio-only: copied project" << std::endl;
        audioOnlyProject.tracks.clear();
        audioOnlyProject.tracks.push_back(*audioTrack);
        std::cerr << "[diag] audio-only: isolated track copied" << std::endl;
        std::cerr << "[diag] audio-only: before isolated track reference" << std::endl;
        auto& isolatedAudioTrack = audioOnlyProject.tracks.front();
        std::cerr << "[diag] audio-only: isolated track reference acquired tracks="
                  << audioOnlyProject.tracks.size()
                  << " clips=" << isolatedAudioTrack.clips.size() << std::endl;
        if (isolatedAudioTrack.clips.empty()) {
            std::cerr << "[diag] audio-only: isolated track unexpectedly has no clips" << std::endl;
        } else {
            std::cerr << "[diag] audio-only: before clip startTick update" << std::endl;
            isolatedAudioTrack.clips[0].startTick = 160; // 100 ms at 100 BPM and 960 PPQ.
            std::cerr << "[diag] audio-only: after clip startTick update" << std::endl;
        }
        std::cerr << "[diag] audio-only: before pan update" << std::endl;
        isolatedAudioTrack.pan = -1.0f;
        std::cerr << "[diag] audio-only: after pan update" << std::endl;
        isolatedAudioTrack.muted = false;
        std::cerr << "[diag] audio-only: before reference buffer construction" << std::endl;
        juce::AudioBuffer<float> referenceRender;
        std::cerr << "[diag] audio-only: after reference buffer construction" << std::endl;
        std::cerr << "[diag] audio-only: before reference render" << std::endl;
        const bool referenceRendered = kubilay::audio::renderProject(
            audioOnlyProject, 8000.0, assetProjectFolder, referenceRender, importError);
        std::cerr << "[diag] audio-only: after reference render success=" << referenceRendered
                  << " samples=" << referenceRender.getNumSamples()
                  << " channels=" << referenceRender.getNumChannels() << std::endl;
        check(referenceRendered,
              "offline renderer includes imported Arrangement audio assets");
        check(referenceRender.getNumSamples() >= 1600,
              "offline render duration includes the positioned audio clip");
        std::cerr << "[diag] audio-only: before positioned/pan magnitude checks" << std::endl;
        check(referenceRender.getMagnitude(0, 800, 800) > 0.01f &&
              referenceRender.getMagnitude(1, 800, 800) == 0.0f,
              "audio clip respects its timeline start and track pan during rendering");
        std::cerr << "[diag] audio-only: after positioned/pan magnitude checks" << std::endl;
        check(referenceRender.getMagnitude(0, 0, 700) == 0.0f,
              "audio clip does not render before its Arrangement start");
        std::cerr << "[diag] audio-only: after pre-roll magnitude check" << std::endl;
        isolatedAudioTrack.muted = true;
        juce::AudioBuffer<float> mutedReferenceRender;
        std::cerr << "[diag] audio-only: before muted render" << std::endl;
        const bool mutedRendered = kubilay::audio::renderProject(
            audioOnlyProject, 8000.0, assetProjectFolder, mutedReferenceRender, importError);
        std::cerr << "[diag] audio-only: after muted render success=" << mutedRendered
                  << " samples=" << mutedReferenceRender.getNumSamples()
                  << " channels=" << mutedReferenceRender.getNumChannels() << std::endl;
        check(mutedRendered &&
              mutedReferenceRender.getMagnitude(0, mutedReferenceRender.getNumSamples()) == 0.0f &&
              mutedReferenceRender.getMagnitude(1, mutedReferenceRender.getNumSamples()) == 0.0f,
              "muted audio track is excluded from the offline mix");
        std::cerr << "[diag] audio-only: muted render assertions complete" << std::endl;
    }
    assetProjectFolder.deleteRecursively();
    relocatedProjectFolder.deleteRecursively();

    std::cerr << "[diag] section: A short generated MP3 fixture exercises the complete reference-audio path." << std::endl;
    // A short generated MP3 fixture exercises the complete reference-audio path.
    const auto mp3TestFolder = juce::File::getSpecialLocation(juce::File::tempDirectory)
                                  .getChildFile("kub1lay_mp3_reference_test");
    const auto mp3ProjectFolder = mp3TestFolder.getChildFile("Project");
    mp3TestFolder.deleteRecursively();
    check(mp3TestFolder.createDirectory(), "temporary MP3 fixture folder is created");
    const auto mp3File = mp3TestFolder.getChildFile("reference-test.mp3");
    const juce::String mp3FixtureBase64 =
        "//tQxAAACixDLlWUgAGBFWYjOtAAB6rDjjOF02TxocEIHFgfXh8YHEYEHonlsy5aD6g7E2vw+GBQFAQDAoJEDE5o0aNsH3iAEAQxOD/BB050+c5fznL+7p93Lg+D4Ph8EAxKAMH9IAEIAAEEABhqOhh7cQgAQxTkZGgxtMo1uIUAgcb7B0p2czA4omYlhMYRhIt7r9bBHQHT4DlEmC1fhah2jCiW/47hhhLiRHr/5ImReLxiXf/y6ZF4vIl0u/xEFQVER7/gqgBSsYA4AdmAPP/7UsQEggpgIRC98QABS4Shoc/sSAHZgTgFyYAgBPGAjgcBltKwGZHsKjmFcA3JgpAHOYEmBeGBUgUhgXIEUYBiAVQNRw6CztWZp1+qijh78q3/rXb9NWjq/enG///vAgijAIFMYDQzWeTa0KMIFDUTNgmcszTENTMIOBKD78E3uJNueDbdkz85LoO/GKewCdHCjOtysWo35Kjvw/d9BFx5Vjb0WfuXnNCAG/ormHu60dEwEkBSMBQAcTAcwLgwMgFvMHdEgDMuIzgzGMRmMG0B//tSxA+DyzRXCg/sRsGNCuEBz9RIOzZUoyQxNzXjlsk2A1DBZpsus9VNvpCr6cijaJnztYA3zHeINXvTkFfeitiWs5KPbfrXVsfv6N3NbUGDgQZLJJphPHJ6qYVsIWGj5wHxowghgYWGC/gdCgAGpF4BpNVgaQlQGVioAUDxQBFy4X02f7c59P1ntIux+YZXXsLkmPHNsb3yi1xlLtl77nNvyxuwgmMYm8j2ZQhRkUumB1wAyKq0ZMXmWohoDubz6GCWBipkH7CqZAIGBmCIgaT/+1LEDwIJzCMQzf9CQV0K4ZX9iNhsl5lSRxmZ3/BuyyBsDWey26X36PIXxfKPUjTOuR6e6j9/+zsvk2jJgvakPlW/ToLCAwDACZgGwBYYDmA3mBwAehhDoYiZwwvrmbhhiphEgIsfrem7xZsz8bHymcnpdh/5RT2CPqyfIq/rjaL709T+9GUd9d8kk0jbjb1e0Vo+f662IOq33/zdAAAxEGWMBnANzAGwBcwDIDgMFaBmjCahI4xuZSaMjnAPDAMgEcwBYAsMAOAAAcANCICJMP/7UsQaAAr8IRM18QACNMIlZz0wAAsADwcALsTkYYY13Hep3e/9n37Ff/KSHo6bldWr/omq0a+j3gAVhhhhAAgAAEgFBgropAAA4wmS5BYCkwswPDIIByYWZnALSL5nWAYDQFJECNbGgHs0V414Dcw4H8ApYDFx2f4lMVEZIPU/8NgJIToQRH/9x7NSDkTb//J81NicGgbEE///NMrok+V2N////RSNCo5cNM+j////+bldjdboFRzQ0z7f////////5uV2N2GDFcqu/4HxEhXi//tSxAWAC7zZTBmVgAAAADSDgAAEhr/VGui3U/w+CmlflQIw+ozH4/l47CWq2v/JJUsWl/UR/+TEE1DY7Ec//+fPmhuilUz/x//nVzjE4c0/Zt8CBcQhsED//lAZNgmLCUCAn//wSDZMQU1FMy4xMDCqqqqqqqqqqqqqqqqqqqqqqqqqqqqqqqqqqqqqqqqqqqqqqqqqqqqqqqqqqqqqqqqqqqqqqqqqqqqqqqqqqqqqqqqqqqqqqqqqqqqqqqqqqqqqqqqqqqqqqqqqqqqqqqqqqqo=";
    juce::MemoryOutputStream mp3Bytes;
    check(juce::Base64::convertFromBase64(mp3Bytes, mp3FixtureBase64),
          "generated MP3 fixture decodes from its test payload");
    check(mp3File.replaceWithData(mp3Bytes.getData(), mp3Bytes.getDataSize()),
          "generated MP3 fixture is written to disk");
    juce::AudioBuffer<float> importedMp3;
    kubilay::audio::AudioFileInfo mp3Info;
    check(kubilay::audio::decodeAudioFile(mp3File, importedMp3, mp3Info, importError),
          "audio importer decodes a real MP3 reference file");
    check(mp3Info.format == "MP3" && mp3Info.sampleRate >= 8000.0 &&
          mp3Info.durationSeconds > 0.0 && importedMp3.getNumSamples() > 0,
          "MP3 importer reports valid format, sample rate and duration");
    auto mp3Project = project;
    std::string mp3AssetId;
    check(kubilay::audio::importAudioReferenceIntoProject(
              mp3File, mp3ProjectFolder, mp3Project, mp3AssetId, importError),
          "MP3 reference is copied into the project Assets folder");
    check(mp3Project.assets.size() == 1 && mp3Project.assets[0].mediaType == "audio/mpeg",
          "MP3 project asset records the MPEG media type");
    check(kubilay::audio::addAudioReferenceClipToProject(
              mp3Project, mp3AssetId, "reference-test", mp3Info.durationSeconds, importError),
          "MP3 reference creates an Arrangement audio clip");
    Project restoredMp3Project;
    check(projectFromJson(projectToJson(mp3Project), restoredMp3Project, jsonError),
          "MP3 project metadata and Arrangement clip survive JSON save/load");
    juce::File restoredMp3File;
    check(kubilay::audio::resolveProjectAudioAsset(
              mp3ProjectFolder, restoredMp3Project, mp3AssetId,
              restoredMp3File, importError),
          "reopened MP3 project resolves its persisted audio asset");
    juce::AudioBuffer<float> reopenedMp3;
    kubilay::audio::AudioFileInfo reopenedMp3Info;
    check(kubilay::audio::decodeAudioFile(
              restoredMp3File, reopenedMp3, reopenedMp3Info, importError),
          "reopened MP3 project decodes its persisted reference audio");
    check(reopenedMp3.getNumChannels() == importedMp3.getNumChannels() &&
          reopenedMp3.getNumSamples() == importedMp3.getNumSamples() &&
          reopenedMp3Info.format == "MP3",
          "MP3 audio samples and metadata survive project close/reopen");
    mp3TestFolder.deleteRecursively();

    juce::AudioBuffer<float> rejectedReference;
    kubilay::audio::AudioFileInfo rejectedInfo;
    check(!kubilay::audio::decodeAudioFile(sampleFolder.getChildFile("missing.wav"),
          rejectedReference, rejectedInfo, importError) && !importError.empty(),
          "audio importer rejects missing files with an error");

    const auto sampleScan = kubilay::audio::scanSampleLibrary(sampleFolder);
    check(sampleScan.error.empty(), "valid sample folder scans without error");
    check(sampleScan.samples.size() == 1, "sample scanner finds WAV audio");
    if (!sampleScan.samples.empty()) {
        check(sampleScan.samples[0].name == "test-kick" &&
              sampleScan.samples[0].channelCount == 1 &&
              sampleScan.samples[0].sampleRate == 8000.0,
              "sample scanner reads name, channel count and sample rate");
        check(sampleScan.samples[0].durationSeconds > 0.09 &&
              sampleScan.samples[0].durationSeconds < 0.11,
              "sample scanner calculates audio duration");
    }
    const auto limitedScan = kubilay::audio::scanSampleLibrary(sampleFolder, 1);
    check(limitedScan.filesExamined <= 1, "sample scan respects the file-count safety limit");
    const auto invalidScan = kubilay::audio::scanSampleLibrary(juce::File());
    check(!invalidScan.error.empty(), "sample scanner rejects an invalid folder");

    std::cerr << "[diag] section: One-shot sample playback: decode the WAV, resample to the output rate and" << std::endl;
    // One-shot sample playback: decode the WAV, resample to the output rate and
    // shift pitch by MIDI semitones without using a synthetic oscillator.
    kubilay::audio::SamplePlayer samplePlayer;
    std::string samplePlayerError;
    check(samplePlayer.load(sampleFile, samplePlayerError), "sample player loads a real WAV file");
    check(samplePlayer.isLoaded() && samplePlayer.getSourceLength() == 800,
          "sample player retains decoded audio data");
    juce::AudioBuffer<float> rootPlayback;
    check(samplePlayer.renderNote(45, 45, 8000.0, 1.0f, rootPlayback, samplePlayerError),
          "sample player renders the root MIDI pitch");
    check(rootPlayback.getNumChannels() == 2 && rootPlayback.getNumSamples() == 800,
          "sample playback creates stereo audio at the expected duration");
    float samplePeak = 0.0f;
    for (int i = 0; i < rootPlayback.getNumSamples(); ++i)
        samplePeak = std::max(samplePeak, std::abs(rootPlayback.getSample(0, i)));
    check(samplePeak > 0.05f, "decoded sample playback contains audible audio");
    juce::AudioBuffer<float> octavePlayback;
    check(samplePlayer.renderNote(57, 45, 8000.0, 0.5f, octavePlayback, samplePlayerError),
          "sample player renders a transposed MIDI pitch");
    check(octavePlayback.getNumSamples() == 400,
          "one-octave pitch increase halves one-shot sample duration");
    juce::AudioBuffer<float> quietPlayback;
    check(samplePlayer.renderNote(45, 45, 8000.0, 0.5f, quietPlayback, samplePlayerError),
          "sample player renders reduced velocity");
    check(std::abs(quietPlayback.getSample(0, 10) - rootPlayback.getSample(0, 10) * 0.5f) < 0.0001f,
          "sample playback applies the requested velocity");
    check(!samplePlayer.renderNote(128, 45, 8000.0, 1.0f, octavePlayback, samplePlayerError),
          "sample player rejects MIDI pitches outside 0-127");

    std::cerr << "[diag] section: Project integration: a clip asset ID resolves to a real WAV and replaces" << std::endl;
    // Project integration: a clip asset ID resolves to a real WAV and replaces
    // the synthetic oscillator path during offline rendering.
    auto sampleProject = project;
    sampleProject.assets.push_back(Asset{"asset-kick", "test-kick.wav", "audio/wav", ""});
    sampleProject.tracks[0].clips[0].sourceAssetId = "asset-kick";
    sampleProject.tracks[0].clips[0].notes[0].noteNumber = 45;
    juce::AudioBuffer<float> sampleProjectRender;
    check(kubilay::audio::renderProject(sampleProject, 8000.0, sampleFolder,
                                        sampleProjectRender, audioError),
          "audio engine resolves and renders a clip's assigned sample asset");
    float integratedSamplePeak = 0.0f;
    for (int ch = 0; ch < sampleProjectRender.getNumChannels(); ++ch)
        for (int i = 0; i < sampleProjectRender.getNumSamples(); ++i)
            integratedSamplePeak = std::max(integratedSamplePeak,
                                             std::abs(sampleProjectRender.getSample(ch, i)));
    check(integratedSamplePeak > 0.01f,
          "sample asset integration produces audible stereo output");

    auto missingSampleProject = sampleProject;
    missingSampleProject.assets[0].relativePath = "missing-sample.wav";
    juce::AudioBuffer<float> missingSampleRender;
    check(!kubilay::audio::renderProject(missingSampleProject, 8000.0, sampleFolder,
                                         missingSampleRender, audioError),
          "audio engine reports a missing assigned sample instead of silently synthesizing");

    samplePlayer.unload();
    check(!samplePlayer.isLoaded(), "sample player releases decoded audio data");

    sampleFolder.deleteRecursively();


    std::cerr << "[diag] section: Reference-analysis input preparation: stable mono fold-down for offline analyzers." << std::endl;
    // Reference-analysis input preparation: stable mono fold-down for offline analyzers.
    {
        using kubilay::analysis::MonoAnalysisBuffer;
        using kubilay::analysis::prepareMonoAnalysisBuffer;
        MonoAnalysisBuffer prepared;
        std::string analysisError;
        const float left[] = {0.25f, -0.5f, 0.75f, -1.0f};
        const float right[] = {0.25f, -0.5f, 0.75f, -1.0f};
        const float* inPhase[] = {left, right};
        check(prepareMonoAnalysisBuffer(inPhase, 2, 4, 44100.0, prepared, analysisError),
              "reference analysis accepts valid stereo input");
        check(prepared.samples.size() == 4 &&
              std::abs(prepared.samples[0] - 0.25f) < 0.0001f &&
              std::abs(prepared.samples[3] + 1.0f) < 0.0001f &&
              prepared.sampleRate == 44100.0 && prepared.sourceChannelCount == 2,
              "in-phase stereo is averaged without changing level or sample rate");

        const float antiLeft[] = {0.4f, -0.2f, 0.8f, -0.6f};
        const float antiRight[] = {-0.4f, 0.2f, -0.8f, 0.6f};
        const float* antiPhase[] = {antiLeft, antiRight};
        check(prepareMonoAnalysisBuffer(antiPhase, 2, 4, 48000.0, prepared, analysisError),
              "reference analysis accepts anti-phase stereo input");
        check(std::abs(prepared.samples[0] - 0.4f) < 0.0001f &&
              std::abs(prepared.samples[2] - 0.8f) < 0.0001f,
              "anti-phase fold-down falls back to the strongest channel instead of cancelling");

        const auto preserved = prepared.samples;
        const float invalidSamples[] = {0.1f, std::numeric_limits<float>::quiet_NaN()};
        const float* invalidInput[] = {invalidSamples};
        check(!prepareMonoAnalysisBuffer(invalidInput, 1, 2, 44100.0, prepared, analysisError) &&
              prepared.samples == preserved,
              "non-finite audio is rejected without modifying the previous analysis buffer");
        check(!prepareMonoAnalysisBuffer(nullptr, 2, 4, 44100.0, prepared, analysisError),
              "null channel array is rejected");
        check(!prepareMonoAnalysisBuffer(inPhase, 2, 4, 0.0, prepared, analysisError),
              "invalid sample rate is rejected");
    }


    std::cerr << "[diag] section: Fixed-size overlapping frames provide stable time-domain features for later tempo/key analysis." << std::endl;
    // Fixed-size overlapping frames provide stable time-domain features for later tempo/key analysis.
    {
        using namespace kubilay::analysis;
        MonoAnalysisBuffer source;
        source.sampleRate = 8.0 * 1000.0;
        source.samples = {1.0f, -1.0f, 1.0f, -1.0f, 0.0f, 0.0f, 0.0f, 0.0f,
                          0.5f, 0.5f, 0.5f, 0.5f, 0.0f, 0.0f};
        std::vector<AnalysisFrame> frames;
        std::string frameError;
        check(buildAnalysisFrames(source, 4, 2, frames, frameError),
              "analysis frame builder accepts valid overlapping windows");
        check(frames.size() == 6, "analysis frame count follows complete-window and hop-size rules");
        if (frames.size() == 6) {
            check(frames[0].startSample == 0 && frames[1].startSample == 2 &&
                  frames[5].startSample == 10,
                  "analysis frames use deterministic hop offsets");
            check(std::abs(frames[0].rms - 1.0f) < 0.0001f &&
                  std::abs(frames[0].peak - 1.0f) < 0.0001f &&
                  std::abs(frames[0].zeroCrossingRate - 1.0f) < 0.0001f,
                  "analysis frame calculates RMS, peak and zero-crossing rate");
            check(std::abs(frames[1].startTimeSeconds - 0.00025) < 1.0e-9,
                  "analysis frame timestamps derive from source sample rate");
            check(frames[4].zeroCrossingRate == 0.0f,
                  "constant positive frame has zero zero-crossing rate");
        }

        const auto previousFrames = frames;
        check(!buildAnalysisFrames(source, 0, 2, frames, frameError) &&
              frames.size() == previousFrames.size() &&
              frames[0].startSample == previousFrames[0].startSample,
              "invalid analysis window leaves prior frame results unchanged");
        check(!buildAnalysisFrames(source, 4, 0, frames, frameError),
              "zero hop size is rejected");
        check(!buildAnalysisFrames(source, 20, 2, frames, frameError),
              "window larger than source is rejected");
        source.samples[3] = std::numeric_limits<float>::infinity();
        check(!buildAnalysisFrames(source, 4, 2, frames, frameError) &&
              frames.size() == previousFrames.size(),
              "non-finite source samples are rejected without replacing frame results");
    }


    std::cerr << "[diag] section: Adaptive onset detection marks local positive RMS-flux peaks." << std::endl;
    // Adaptive onset detection marks local positive RMS-flux peaks.
    {
        using namespace kubilay::analysis;
        std::vector<AnalysisFrame> frames(8);
        const float levels[] = {0.0f, 0.0f, 0.1f, 0.8f, 0.1f, 0.1f, 0.7f, 0.1f};
        for (std::size_t i = 0; i < frames.size(); ++i) {
            frames[i].startSample = i * 256;
            frames[i].startTimeSeconds = static_cast<double>(i) * 0.005333333333;
            frames[i].rms = levels[i];
        }
        std::vector<OnsetEvent> onsets;
        std::string onsetError;
        check(detectOnsets(frames, 0.5f, 2, onsets, onsetError),
              "onset detector accepts valid monotonic analysis frames");
        check(onsets.size() == 2, "onset detector finds two separated energy-rise peaks");
        if (onsets.size() == 2) {
            check(onsets[0].frameIndex == 3 && onsets[1].frameIndex == 6,
                  "onset detector reports the expected local maxima");
            check(onsets[0].startSample == 768 && onsets[1].startSample == 1536 &&
                  onsets[0].strength > onsets[1].strength,
                  "onset events retain sample positions and relative rise strength");
        }

        const auto previousOnsets = onsets;
        check(!detectOnsets(frames, -1.0f, 2, onsets, onsetError) &&
              onsets.size() == previousOnsets.size(),
              "negative onset threshold is rejected without replacing prior results");
        auto invalidFrames = frames;
        invalidFrames[4].startTimeSeconds = invalidFrames[3].startTimeSeconds;
        check(!detectOnsets(invalidFrames, 0.5f, 2, onsets, onsetError) &&
              onsets.size() == previousOnsets.size(),
              "non-monotonic frame timestamps are rejected atomically");
        check(!detectOnsets(std::vector<AnalysisFrame>(2), 0.5f, 1, onsets, onsetError),
              "onset detector rejects insufficient frame history");
    }


    std::cerr << "[diag] section: Tempo estimation evaluates beat multiples instead of blindly selecting" << std::endl;
    // Tempo estimation evaluates beat multiples instead of blindly selecting
    // the strongest slower periodicity (the classic half-tempo failure).
    {
        using namespace kubilay::analysis;
        std::vector<OnsetEvent> onsets;
        for (std::size_t i = 0; i < 9; ++i) {
            OnsetEvent event;
            event.frameIndex = i;
            event.startSample = i * 22050;
            event.timeSeconds = static_cast<double>(i) * 0.5;
            event.strength = 1.0f;
            onsets.push_back(event);
        }
        TempoEstimate estimate;
        std::string tempoError;
        check(estimateTempo(onsets, 40.0, 240.0, estimate, tempoError),
              "tempo estimator accepts evenly spaced beat onsets");
        check(std::abs(estimate.bpm - 120.0) < 0.01 &&
              estimate.confidence > 0.99f && estimate.intervalCount == 8,
              "120 BPM onset intervals are reported as 120 BPM, not half tempo");

        auto missedBeatOnsets = onsets;
        missedBeatOnsets.erase(missedBeatOnsets.begin() + 1);
        check(estimateTempo(missedBeatOnsets, 40.0, 240.0, estimate, tempoError) &&
              std::abs(estimate.bpm - 120.0) < 0.01,
              "tempo estimator compensates for a missed beat using interval multiples");

    std::cerr << "[diag] section: A long gap caused by several consecutive missed attacks should not" << std::endl;
        // A long gap caused by several consecutive missed attacks should not
        // force the estimator to abandon an otherwise stable pulse.
        std::vector<OnsetEvent> sparseOnsets;
        for (std::size_t i = 0; i < 19; ++i) {
            if (i >= 4 && i <= 8)
                continue;
            OnsetEvent event;
            event.frameIndex = i;
            event.startSample = i * 1000;
            event.timeSeconds = static_cast<double>(i) * (60.0 / 90.0);
            event.strength = 1.0f;
            sparseOnsets.push_back(event);
        }
        check(estimateTempo(sparseOnsets, 40.0, 200.0, estimate, tempoError) &&
              std::abs(estimate.bpm - 90.0) < 0.05 &&
              estimate.confidence > 0.95f,
              "tempo estimator recovers a stable pulse across a six-beat onset gap");

    std::cerr << "[diag] section: A few false-positive onset detections should not pull the fitted" << std::endl;
        // A few false-positive onset detections should not pull the fitted
        // pulse away from the regular beat grid.
        std::vector<OnsetEvent> noisyOnsets;
        for (std::size_t i = 0; i < 19; ++i) {
            OnsetEvent beat;
            beat.frameIndex = i;
            beat.startSample = i * 1000;
            beat.timeSeconds = static_cast<double>(i) * 0.6;
            beat.strength = 1.0f;
            noisyOnsets.push_back(beat);
            if (i == 3 || i == 8 || i == 13) {
                OnsetEvent falsePositive = beat;
                falsePositive.timeSeconds += 0.25;
                falsePositive.strength = 0.2f;
                noisyOnsets.push_back(falsePositive);
            }
        }
        std::sort(noisyOnsets.begin(), noisyOnsets.end(),
                  [](const OnsetEvent& left, const OnsetEvent& right) {
                      return left.timeSeconds < right.timeSeconds;
                  });
        check(estimateTempo(noisyOnsets, 60.0, 180.0, estimate, tempoError) &&
              std::abs(estimate.bpm - 100.0) < 0.5 &&
              estimate.confidence > 0.55f,
              "tempo estimator resists occasional false-positive onset detections");

    std::cerr << "[diag] section: Weak accidental attacks should have less influence than strong beat attacks." << std::endl;
        // Weak accidental attacks should have less influence than strong beat attacks.
        std::vector<OnsetEvent> strengthWeightedOnsets;
        for (std::size_t i = 0; i < 21; ++i) {
            OnsetEvent beat;
            beat.frameIndex = i;
            beat.timeSeconds = static_cast<double>(i) * 0.6;
            beat.strength = 1.0f;
            strengthWeightedOnsets.push_back(beat);
            if (i == 4 || i == 10 || i == 16) {
                OnsetEvent weak = beat;
                weak.timeSeconds += 0.22;
                weak.strength = 0.01f;
                strengthWeightedOnsets.push_back(weak);
            }
        }
        std::sort(strengthWeightedOnsets.begin(), strengthWeightedOnsets.end(),
                  [](const OnsetEvent& left, const OnsetEvent& right) {
                      return left.timeSeconds < right.timeSeconds;
                  });
        check(estimateTempo(strengthWeightedOnsets, 60.0, 180.0, estimate, tempoError) &&
              std::abs(estimate.bpm - 100.0) < 0.5 &&
              estimate.confidence > 0.75f,
              "tempo fitting gives weak false-positive attacks less influence than strong beats");

    std::cerr << "[diag] section: Zero-strength inputs retain compatibility with callers that omit onset strength." << std::endl;
        // Zero-strength inputs retain compatibility with callers that omit onset strength.
        auto unweightedOnsets = onsets;
        for (auto& event : unweightedOnsets)
            event.strength = 0.0f;
        check(estimateTempo(unweightedOnsets, 40.0, 240.0, estimate, tempoError) &&
              std::abs(estimate.bpm - 120.0) < 0.01,
              "tempo fitting falls back to uniform weights when all onset strengths are zero");

        auto invalidStrengthOnsets = onsets;
        invalidStrengthOnsets[2].strength = std::numeric_limits<float>::quiet_NaN();
        check(!estimateTempo(invalidStrengthOnsets, 40.0, 240.0, estimate, tempoError),
              "tempo estimator rejects non-finite onset strengths");

    std::cerr << "[diag] section: Beat-grid phase should align the regular pulse and ignore weak off-grid attacks." << std::endl;
        // Beat-grid phase should align the regular pulse and ignore weak off-grid attacks.
        std::vector<OnsetEvent> phaseOnsets;
        for (std::size_t i = 0; i < 17; ++i) {
            OnsetEvent beat;
            beat.frameIndex = i;
            beat.timeSeconds = 0.13 + static_cast<double>(i) * 0.5;
            beat.strength = 1.0f;
            phaseOnsets.push_back(beat);
            if (i == 4 || i == 9 || i == 14) {
                OnsetEvent weak = beat;
                weak.timeSeconds += 0.19;
                weak.strength = 0.01f;
                phaseOnsets.push_back(weak);
            }
        }
        std::sort(phaseOnsets.begin(), phaseOnsets.end(),
                  [](const OnsetEvent& left, const OnsetEvent& right) {
                      return left.timeSeconds < right.timeSeconds;
                  });
        BeatGrid grid;
        TempoEstimate phaseTempo{120.0, 0.95f, phaseOnsets.size() - 1};
        check(estimateBeatGrid(phaseOnsets, phaseTempo, grid, tempoError),
              "beat-grid estimator accepts a valid tempo and onset sequence");
        check(grid.beatTimesSeconds.size() >= 15 &&
              std::abs(grid.phaseSeconds - 0.13) < 0.03 &&
              grid.confidence > 0.80f,
              "beat-grid phase follows strong periodic attacks rather than weak off-grid events");
        if (grid.beatTimesSeconds.size() >= 2)
            check(std::abs((grid.beatTimesSeconds[1] - grid.beatTimesSeconds[0]) - 0.5) < 1.0e-9,
                  "beat-grid positions preserve the estimated beat interval");

    std::cerr << "[diag] section: Beat-grid confidence is bounded by the tempo estimate it depends on." << std::endl;
        // Beat-grid confidence is bounded by the tempo estimate it depends on.
        auto uncertainTempo = phaseTempo;
        uncertainTempo.confidence = 0.35f;
        BeatGrid uncertainConfidenceGrid;
        check(estimateBeatGrid(phaseOnsets, uncertainTempo,
                              uncertainConfidenceGrid, tempoError) &&
              uncertainConfidenceGrid.confidence <= uncertainTempo.confidence &&
              uncertainConfidenceGrid.confidence > 0.25f,
              "beat-grid confidence is bounded by the underlying tempo confidence");

        const auto preservedGrid = grid.beatTimesSeconds;
        check(!estimateBeatGrid(phaseOnsets, TempoEstimate{}, grid, tempoError) &&
              grid.beatTimesSeconds == preservedGrid,
              "invalid tempo leaves the previous beat grid unchanged");
        auto invalidPhaseOnsets = phaseOnsets;
        invalidPhaseOnsets[2].strength = -0.1f;
        check(!estimateBeatGrid(invalidPhaseOnsets, phaseTempo, grid, tempoError) &&
              grid.beatTimesSeconds == preservedGrid,
              "negative onset strength is rejected without replacing the previous beat grid");

    std::cerr << "[diag] section: Bar-grid inference should identify repeated strong downbeat accents." << std::endl;
        // Bar-grid inference should identify repeated strong downbeat accents.
        std::vector<OnsetEvent> barAccents;
        BeatGrid syntheticBeatGrid;
        syntheticBeatGrid.bpm = 120.0;
        syntheticBeatGrid.phaseSeconds = 0.1;
        syntheticBeatGrid.confidence = 0.95f;
        for (std::size_t i = 0; i < 32; ++i) {
            const double beatTime = 0.1 + static_cast<double>(i) * 0.5;
            syntheticBeatGrid.beatTimesSeconds.push_back(beatTime);
            OnsetEvent accent;
            accent.frameIndex = i;
            accent.timeSeconds = beatTime;
            accent.strength = (i % 4 == 0) ? 2.0f : 0.5f;
            barAccents.push_back(accent);
        }
        BarGrid bars;
        check(estimateBarGrid(barAccents, syntheticBeatGrid, 4, bars, tempoError),
              "bar-grid estimator accepts a valid four-beat meter");
        check(bars.beatsPerBar == 4 && bars.downbeatBeatIndex == 0 &&
              bars.barStartTimesSeconds.size() == 8 && bars.confidence > 0.70f,
              "bar-grid estimator locates repeated downbeat accents in 4/4");

    std::cerr << "[diag] section: Validate common triple, compound-duple, and odd-meter groupings." << std::endl;
        // Validate common triple, compound-duple, and odd-meter groupings.
        std::cerr << "[diag] entering meter fixtures\n";
        const std::size_t meterFixtures[] = {3, 5, 6};
        for (const std::size_t meter : meterFixtures) {
            BeatGrid meterGrid;
            meterGrid.bpm = 120.0;
            meterGrid.phaseSeconds = 0.1;
            meterGrid.confidence = 0.9f;
            std::vector<OnsetEvent> meterAccents;
            for (std::size_t beat = 0; beat < 48; ++beat) {
                const double beatTime = 0.1 + static_cast<double>(beat) * 0.5;
                meterGrid.beatTimesSeconds.push_back(beatTime);
                OnsetEvent accent;
                accent.frameIndex = beat;
                accent.timeSeconds = beatTime;
                accent.strength = (beat % meter == 0) ? 2.0f : 0.35f;
                meterAccents.push_back(accent);
            }
            BarGrid meterBars;
            std::cerr << "[diag] before meter=" << meter << "\n";
            const bool meterEstimated = estimateBarGrid(
                meterAccents, meterGrid, meter, meterBars, tempoError);
            std::cerr << "[diag] after meter=" << meter << " estimated=" << meterEstimated << " bars=" << meterBars.barStartTimesSeconds.size() << "\n";
            check(meterEstimated && meterBars.beatsPerBar == meter &&
                  meterBars.downbeatBeatIndex == 0 &&
                  meterBars.barStartTimesSeconds.size() == 48 / meter,
                  "bar-grid estimator preserves the repeated downbeat in a supported meter");
        }

        std::cerr << "[diag] meter fixtures complete\n";
    std::cerr << "[diag] section: Downbeat contrast cannot make the bar grid more certain than its" << std::endl;
        // Downbeat contrast cannot make the bar grid more certain than its
        // underlying beat grid.
        auto uncertainBeatGrid = syntheticBeatGrid;
        uncertainBeatGrid.confidence = 0.4f;
        BarGrid uncertainBars;
        check(estimateBarGrid(barAccents, uncertainBeatGrid, 4,
                              uncertainBars, tempoError) &&
              uncertainBars.confidence <= uncertainBeatGrid.confidence &&
              uncertainBars.confidence > 0.25f,
              "bar-grid confidence is bounded by the underlying beat-grid confidence");
    std::cerr << "[diag] section: Downbeat confidence must reflect how many complete bars contain" << std::endl;
        // Downbeat confidence must reflect how many complete bars contain
        // usable accent evidence, not just the contrast inside one isolated bar.
        auto sparseBarAccents = barAccents;
        sparseBarAccents.erase(
            std::remove_if(sparseBarAccents.begin(), sparseBarAccents.end(),
                           [](const OnsetEvent& event) {
                               return event.timeSeconds >= 2.1;
                           }),
            sparseBarAccents.end());
        BarGrid sparseBars;
        check(estimateBarGrid(sparseBarAccents, syntheticBeatGrid, 4,
                              sparseBars, tempoError) &&
              sparseBars.confidence < bars.confidence &&
              sparseBars.confidence > 0.0f,
              "bar-grid confidence decreases when accent evidence covers only a small part of the clip");

    std::cerr << "[diag] section: Repeated downbeat-only evidence should be less certain than" << std::endl;
        // Repeated downbeat-only evidence should be less certain than
        // accents distributed across every beat in each complete bar.
        std::vector<OnsetEvent> downbeatOnlyAccents;
        for (std::size_t bar = 0; bar < 8; ++bar) {
            auto accent = barAccents[bar * 4];
            downbeatOnlyAccents.push_back(accent);
        }
        BarGrid downbeatOnlyBars;
        check(estimateBarGrid(downbeatOnlyAccents, syntheticBeatGrid, 4,
                              downbeatOnlyBars, tempoError) &&
              downbeatOnlyBars.confidence < bars.confidence &&
              downbeatOnlyBars.confidence > 0.0f,
              "bar-grid confidence reflects beat-level evidence coverage within active bars");

    std::cerr << "[diag] section: One unusually loud syncopated bar must not outweigh the repeated" << std::endl;
        // One unusually loud syncopated bar must not outweigh the repeated
        // downbeat pattern across quieter bars.
        std::vector<OnsetEvent> dynamicBarAccents;
        BeatGrid dynamicBeatGrid;
        dynamicBeatGrid.bpm = 120.0;
        dynamicBeatGrid.phaseSeconds = 0.1;
        dynamicBeatGrid.confidence = 0.95f;
        for (std::size_t i = 0; i < 32; ++i) {
            const double beatTime = 0.1 + static_cast<double>(i) * 0.5;
            dynamicBeatGrid.beatTimesSeconds.push_back(beatTime);
            OnsetEvent accent;
            accent.frameIndex = i;
            accent.timeSeconds = beatTime;
            accent.strength = (i % 4 == 0) ? 2.0f : 0.25f;
            if (i / 4 == 2 && i % 4 == 1)
                accent.strength = 50.0f;
            dynamicBarAccents.push_back(accent);
        }
        BarGrid dynamicBars;
        check(estimateBarGrid(dynamicBarAccents, dynamicBeatGrid, 4, dynamicBars, tempoError) &&
              dynamicBars.downbeatBeatIndex == 0,
              "bar-grid phase resists one unusually loud syncopated bar");

    std::cerr << "[diag] section: A shifted downbeat phase at the tail must not emit a partial final bar." << std::endl;
        // A shifted downbeat phase at the tail must not emit a partial final bar.
        std::vector<OnsetEvent> shiftedBarAccents;
        BeatGrid shiftedBeatGrid;
        shiftedBeatGrid.bpm = 120.0;
        shiftedBeatGrid.phaseSeconds = 0.1;
        shiftedBeatGrid.confidence = 0.95f;
        for (std::size_t i = 0; i < 32; ++i) {
            const double beatTime = 0.1 + static_cast<double>(i) * 0.5;
            shiftedBeatGrid.beatTimesSeconds.push_back(beatTime);
            OnsetEvent accent;
            accent.frameIndex = i;
            accent.timeSeconds = beatTime;
            accent.strength = (i % 4 == 3) ? 2.0f : 0.5f;
            shiftedBarAccents.push_back(accent);
        }
        BarGrid shiftedBars;
        check(estimateBarGrid(shiftedBarAccents, shiftedBeatGrid, 4, shiftedBars, tempoError) &&
              shiftedBars.downbeatBeatIndex == 3 &&
              shiftedBars.barStartTimesSeconds.size() == 7 &&
              std::abs(shiftedBars.barStartTimesSeconds.back() - 13.6) < 1.0e-9,
              "bar-grid omits an incomplete final bar when downbeat phase is shifted");

    std::cerr << "[diag] section: Finite but extreme out-of-range timestamps must be ignored safely" << std::endl;
        // Finite but extreme out-of-range timestamps must be ignored safely
        // rather than overflowing the integer beat-index conversion.
        auto extremeOutOfRangeAccents = barAccents;
        OnsetEvent extremeOutOfRangeAccent;
        extremeOutOfRangeAccent.timeSeconds = 1.0e300;
        extremeOutOfRangeAccent.strength = 1.0f;
        extremeOutOfRangeAccents.push_back(extremeOutOfRangeAccent);
        BarGrid extremeRangeBars;
        check(estimateBarGrid(extremeOutOfRangeAccents, syntheticBeatGrid, 4,
                              extremeRangeBars, tempoError) &&
              extremeRangeBars.downbeatBeatIndex == bars.downbeatBeatIndex &&
              extremeRangeBars.barStartTimesSeconds == bars.barStartTimesSeconds,
              "bar-grid safely ignores finite onset timestamps beyond the beat range");

        const auto preservedBars = bars.barStartTimesSeconds;
        check(!estimateBarGrid(barAccents, syntheticBeatGrid, 1, bars, tempoError) &&
              bars.barStartTimesSeconds == preservedBars,
              "unsupported meter leaves the previous bar grid unchanged");

        auto phaseMismatchBeatGrid = syntheticBeatGrid;
        phaseMismatchBeatGrid.phaseSeconds = 0.2;
        check(!estimateBarGrid(barAccents, phaseMismatchBeatGrid, 4, bars, tempoError) &&
              bars.barStartTimesSeconds == preservedBars,
              "bar-grid rejects beat positions inconsistent with the declared beat phase");

        auto outOfRangePhaseBeatGrid = syntheticBeatGrid;
        outOfRangePhaseBeatGrid.phaseSeconds = 0.5;
        check(!estimateBarGrid(barAccents, outOfRangePhaseBeatGrid, 4, bars, tempoError) &&
              bars.barStartTimesSeconds == preservedBars,
              "bar-grid rejects a phase outside the beat interval");

        auto invalidBeatGrid = syntheticBeatGrid;
        invalidBeatGrid.beatTimesSeconds[5] += 0.1;
        check(!estimateBarGrid(barAccents, invalidBeatGrid, 4, bars, tempoError) &&
              bars.barStartTimesSeconds == preservedBars,
              "irregular beat positions are rejected without replacing the previous bar grid");

    std::cerr << "[diag] section: Accents that fall between beats must not create artificial metrical evidence." << std::endl;
        // Accents that fall between beats must not create artificial metrical evidence.
        auto offGridAccents = barAccents;
        for (auto& accent : offGridAccents)
            accent.timeSeconds += 0.25;
        check(!estimateBarGrid(offGridAccents, syntheticBeatGrid, 4, bars, tempoError) &&
              bars.barStartTimesSeconds == preservedBars,
              "bar-grid rejects accents outside beat-alignment tolerance without replacing prior bars");

    std::cerr << "[diag] section: Repeated detections of the same transient inside one beat window" << std::endl;
        // Repeated detections of the same transient inside one beat window
        // must not count as multiple independent accent observations.
        auto duplicatedBeatAccents = barAccents;
        for (std::size_t i = 0; i < barAccents.size(); ++i) {
            if (i % 4 == 1) {
                auto duplicate = barAccents[i];
                duplicate.timeSeconds += 0.01;
                duplicatedBeatAccents.push_back(duplicate);
            }
        }
        std::sort(duplicatedBeatAccents.begin(), duplicatedBeatAccents.end(),
                  [](const OnsetEvent& left, const OnsetEvent& right) {
                      return left.timeSeconds < right.timeSeconds;
                  });
        BarGrid duplicatedBars;
        check(estimateBarGrid(duplicatedBeatAccents, syntheticBeatGrid, 4,
                              duplicatedBars, tempoError) &&
              duplicatedBars.downbeatBeatIndex == bars.downbeatBeatIndex &&
              std::abs(duplicatedBars.confidence - bars.confidence) < 1.0e-6f,
              "duplicate detections within a beat window do not inflate bar accent evidence");

    std::cerr << "[diag] section: Validate common musical tempos across a broad operating range." << std::endl;
        // Validate common musical tempos across a broad operating range.
        const double referenceTempos[] = {60.0, 90.0, 120.0, 140.0, 160.0};
        for (const double referenceBpm : referenceTempos) {
            std::vector<OnsetEvent> tempoFixture;
            const double beatSeconds = 60.0 / referenceBpm;
            for (std::size_t i = 0; i < 13; ++i) {
                OnsetEvent event;
                event.frameIndex = i;
                event.startSample = i * 1000;
                event.timeSeconds = static_cast<double>(i) * beatSeconds;
                event.strength = 1.0f;
                tempoFixture.push_back(event);
            }
            TempoEstimate rangeEstimate;
            const bool estimated = estimateTempo(tempoFixture, 40.0, 200.0,
                                                 rangeEstimate, tempoError);
            check(estimated && std::abs(rangeEstimate.bpm - referenceBpm) < 0.05,
                  "tempo estimator accurately resolves a common BPM across the supported range");
            check(estimated && rangeEstimate.confidence > 0.99f &&
                  rangeEstimate.intervalCount == 12,
                  "stable tempo fixtures produce high confidence and complete interval counts");
        }

    std::cerr << "[diag] section: If every detected attack is one second apart, 60 BPM is the" << std::endl;
        // If every detected attack is one second apart, 60 BPM is the
        // directly supported pulse; do not report its unsupported 120 BPM double.
        std::vector<OnsetEvent> oneSecondOnsets;
        for (std::size_t i = 0; i < 13; ++i) {
            OnsetEvent event;
            event.frameIndex = i;
            event.startSample = i * 1000;
            event.timeSeconds = static_cast<double>(i);
            event.strength = 1.0f;
            oneSecondOnsets.push_back(event);
        }
        check(estimateTempo(oneSecondOnsets, 40.0, 200.0, estimate, tempoError) &&
              std::abs(estimate.bpm - 60.0) < 0.05,
              "tempo ambiguity prefers the pulse supported by direct beat-to-beat attacks");

    std::cerr << "[diag] section: A mixture of beat intervals and occasional missed beats must retain" << std::endl;
        // A mixture of beat intervals and occasional missed beats must retain
        // the faster pulse when the shorter intervals directly support it.
        std::vector<OnsetEvent> mixedMissedBeatOnsets;
        double mixedTime = 0.0;
        for (std::size_t i = 0; i < 17; ++i) {
            OnsetEvent event;
            event.frameIndex = i;
            event.startSample = i * 1000;
            event.timeSeconds = mixedTime;
            event.strength = 1.0f;
            mixedMissedBeatOnsets.push_back(event);
            mixedTime += (i % 3 == 1) ? 1.0 : 0.5;
        }
        check(estimateTempo(mixedMissedBeatOnsets, 40.0, 200.0, estimate, tempoError) &&
              std::abs(estimate.bpm - 120.0) < 0.8,
              "tempo ambiguity preserves the faster pulse when direct beat evidence exists");

    std::cerr << "[diag] section: Small alternating timing deviations simulate real onset jitter." << std::endl;
        // Small alternating timing deviations simulate real onset jitter.
        std::vector<OnsetEvent> jitteredOnsets;
        for (std::size_t i = 0; i < 17; ++i) {
            OnsetEvent event;
            event.frameIndex = i;
            event.startSample = i * 1000;
            event.timeSeconds = static_cast<double>(i) * 0.5 + (i % 2 == 0 ? 0.0 : 0.004);
            event.strength = 1.0f;
            jitteredOnsets.push_back(event);
        }
        check(estimateTempo(jitteredOnsets, 40.0, 200.0, estimate, tempoError) &&
              std::abs(estimate.bpm - 120.0) < 3.0 &&
              estimate.confidence > 0.95f,
              "tempo estimate remains stable under small alternating onset timing jitter");

    std::cerr << "[diag] section: Weighted least-squares refinement should recover tempo from" << std::endl;
        // Weighted least-squares refinement should recover tempo from
        // alternating early/late onset timing without inheriting seed bias.
        std::vector<OnsetEvent> quantizedJitterOnsets;
        const double jitterPattern[] = {0.0, 0.012, -0.006, 0.008, -0.010, 0.004};
        for (std::size_t i = 0; i < 31; ++i) {
            OnsetEvent event;
            event.frameIndex = i;
            event.startSample = i * 1000;
            event.timeSeconds = static_cast<double>(i) * (60.0 / 127.0) +
                                jitterPattern[i % 6];
            event.strength = 1.0f;
            quantizedJitterOnsets.push_back(event);
        }
        check(estimateTempo(quantizedJitterOnsets, 80.0, 180.0, estimate, tempoError) &&
              std::abs(estimate.bpm - 127.0) < 0.8 &&
              estimate.confidence > 0.90f,
              "weighted tempo refinement recovers the reference BPM from alternating onset jitter");

    std::cerr << "[diag] section: The requested BPM window must constrain candidate selection." << std::endl;
        // The requested BPM window must constrain candidate selection.
        check(estimateTempo(onsets, 100.0, 180.0, estimate, tempoError) &&
              estimate.bpm >= 100.0 && estimate.bpm <= 180.0 &&
              std::abs(estimate.bpm - 120.0) < 0.01,
              "tempo estimator respects a narrowed BPM search window");

        const auto previousBpm = estimate.bpm;
        auto invalidOnsets = onsets;
        invalidOnsets[3].timeSeconds = invalidOnsets[2].timeSeconds;
        check(!estimateTempo(invalidOnsets, 40.0, 240.0, estimate, tempoError) &&
              estimate.bpm == previousBpm,
              "non-monotonic onset times are rejected without replacing prior tempo");

        check(!estimateTempo(onsets, 240.0, 40.0, estimate, tempoError),
              "invalid tempo range is rejected");
    }


    std::cerr << "[diag] section: Chroma extraction should concentrate energy on the pitch classes present in a synthetic C-major phrase." << std::endl;
    // Chroma extraction should concentrate energy on the pitch classes present
    // in a deterministic C-major phrase, without claiming a key on its own.
    {
        using namespace kubilay::analysis;
        MonoAnalysisBuffer tonalSource;
        tonalSource.sampleRate = 8000.0;
        const int notes[] = {60, 64, 67, 72};
        constexpr double sampleRate = 8000.0;
        constexpr std::size_t samplesPerNote = 8000;
        for (const int note : notes) {
            const double frequency = 440.0 * std::pow(2.0, (note - 69) / 12.0);
            for (std::size_t i = 0; i < samplesPerNote; ++i) {
                const double time = static_cast<double>(i) / sampleRate;
                tonalSource.samples.push_back(static_cast<float>(
                    0.7 * std::sin(2.0 * 3.141592653589793 * frequency * time)));
            }
        }
        PitchClassProfile profile;
        std::string chromaError;
        check(analyzePitchClassProfile(tonalSource, profile, chromaError),
              "pitch-class analyzer accepts a finite tonal reference");
        double profileSum = 0.0;
        for (const float value : profile.normalizedEnergy)
            profileSum += value;
        check(std::abs(profileSum - 1.0) < 0.0001 &&
              profile.analyzedFrameCount > 0,
              "pitch-class energies are normalized and report analyzed frame count");
        check(profile.normalizedEnergy[0] > 0.20f &&
              profile.normalizedEnergy[4] > 0.20f &&
              profile.normalizedEnergy[7] > 0.20f,
              "C, E and G pitch classes dominate the synthetic C-major phrase");

        const auto previousProfile = profile.normalizedEnergy;
        auto invalidTonalSource = tonalSource;
        invalidTonalSource.samples[100] = std::numeric_limits<float>::quiet_NaN();
        check(!analyzePitchClassProfile(invalidTonalSource, profile, chromaError) &&
              profile.normalizedEnergy == previousProfile,
              "non-finite tonal input is rejected without replacing the prior chroma profile");
        MonoAnalysisBuffer silence;
        silence.sampleRate = sampleRate;
        silence.samples.assign(8192, 0.0f);
        check(!analyzePitchClassProfile(silence, profile, chromaError) &&
              profile.normalizedEnergy == previousProfile,
              "silent audio is rejected without replacing the prior chroma profile");
        MonoAnalysisBuffer tooShort;
        tooShort.sampleRate = sampleRate;
        tooShort.samples.assign(2048, 0.1f);
        check(!analyzePitchClassProfile(tooShort, profile, chromaError),
              "pitch-class analyzer rejects audio shorter than one analysis window");
    }


    std::cerr << "[diag] section: Key estimation should identify major and relative-minor tonal profiles." << std::endl;
    {
        using namespace kubilay::analysis;
        const auto makeScaleProfile = [](const std::array<std::size_t, 7>& scale,
                                         std::size_t tonic) {
            PitchClassProfile profile;
            profile.analyzedFrameCount = 64;
            for (const auto pitch : scale)
                profile.normalizedEnergy[(pitch + tonic) % 12] = 0.12f;
            profile.normalizedEnergy[tonic] = 0.24f;
            profile.normalizedEnergy[(tonic + 7) % 12] = 0.16f;
            float total = 0.0f;
            for (const auto value : profile.normalizedEnergy)
                total += value;
            for (auto& value : profile.normalizedEnergy)
                value /= total;
            return profile;
        };
        const std::array<std::size_t, 7> majorScale = {0, 2, 4, 5, 7, 9, 11};
        const std::array<std::size_t, 7> minorScale = {0, 2, 3, 5, 7, 8, 10};
        KeyEstimate key;
        std::string keyError;
        const auto cMajorProfile = makeScaleProfile(majorScale, 0);
        check(estimateMusicalKey(cMajorProfile, key, keyError) &&
              key.tonicPitchClass == 0 && !key.isMinor,
              "key estimator identifies a synthetic C-major tonal profile");
        check(key.confidence > 0.70f && key.runnerUpMargin >= 0.0f,
              "key estimate exposes bounded confidence and runner-up separation");

        const auto aMinorProfile = makeScaleProfile(minorScale, 9);
        check(estimateMusicalKey(aMinorProfile, key, keyError) &&
              key.tonicPitchClass == 9 && key.isMinor,
              "key estimator identifies a synthetic A-minor tonal profile");

        const auto previousTonic = key.tonicPitchClass;
        auto invalidProfile = cMajorProfile;
        invalidProfile.normalizedEnergy[3] = std::numeric_limits<float>::quiet_NaN();
        check(!estimateMusicalKey(invalidProfile, key, keyError) &&
              key.tonicPitchClass == previousTonic,
              "non-finite chroma values are rejected without replacing the prior key estimate");
        PitchClassProfile uniformProfile;
        uniformProfile.analyzedFrameCount = 32;
        uniformProfile.normalizedEnergy.fill(1.0f / 12.0f);
        check(!estimateMusicalKey(uniformProfile, key, keyError) &&
              key.tonicPitchClass == previousTonic,
              "uniform chroma energy is rejected as tonally ambiguous");
        PitchClassProfile emptyProfile;
        check(!estimateMusicalKey(emptyProfile, key, keyError),
              "empty chroma profiles are rejected");
    }

    std::cerr << "[diag] section: Diatonic scale estimation should distinguish all seven modes across all tonic notes." << std::endl;
    {
        using namespace kubilay::analysis;
        constexpr std::array<std::array<std::size_t, 7>, 7> intervals = {{
            {{0, 2, 4, 5, 7, 9, 11}}, {{0, 2, 3, 5, 7, 9, 10}},
            {{0, 1, 3, 5, 7, 8, 10}}, {{0, 2, 4, 6, 7, 9, 11}},
            {{0, 2, 4, 5, 7, 9, 10}}, {{0, 2, 3, 5, 7, 8, 10}},
            {{0, 1, 3, 5, 6, 8, 10}}
        }};
        constexpr std::array<std::array<float, 7>, 7> degreeEnergy = {{
            {{0.24f, 0.07f, 0.13f, 0.08f, 0.20f, 0.12f, 0.16f}},
            {{0.24f, 0.08f, 0.13f, 0.09f, 0.20f, 0.15f, 0.11f}},
            {{0.24f, 0.14f, 0.08f, 0.15f, 0.20f, 0.09f, 0.10f}},
            {{0.24f, 0.08f, 0.13f, 0.15f, 0.20f, 0.09f, 0.11f}},
            {{0.24f, 0.07f, 0.13f, 0.09f, 0.20f, 0.12f, 0.15f}},
            {{0.24f, 0.09f, 0.13f, 0.09f, 0.20f, 0.15f, 0.10f}},
            {{0.24f, 0.14f, 0.08f, 0.15f, 0.20f, 0.09f, 0.10f}}
        }};
        ScaleEstimate scale;
        std::string scaleError;
        for (std::size_t mode = 0; mode < intervals.size(); ++mode) {
            for (std::size_t tonic = 0; tonic < 12; ++tonic) {
                PitchClassProfile fixture;
                fixture.analyzedFrameCount = 64;
                for (std::size_t degree = 0; degree < 7; ++degree)
                    fixture.normalizedEnergy[(tonic + intervals[mode][degree]) % 12] =
                        degreeEnergy[mode][degree];
                float total = 0.0f;
                for (const float value : fixture.normalizedEnergy)
                    total += value;
                for (auto& value : fixture.normalizedEnergy)
                    value /= total;

                check(estimateDiatonicScale(fixture, scale, scaleError) &&
                      scale.tonicPitchClass == tonic &&
                      static_cast<std::size_t>(scale.mode) == mode,
                      "scale estimator identifies each synthetic tonic and diatonic mode");
            }
        }

        PitchClassProfile uniformScaleProfile;
        uniformScaleProfile.analyzedFrameCount = 32;
        uniformScaleProfile.normalizedEnergy.fill(1.0f / 12.0f);
        const auto previousScaleTonic = scale.tonicPitchClass;
        check(!estimateDiatonicScale(uniformScaleProfile, scale, scaleError) &&
              scale.tonicPitchClass == previousScaleTonic,
              "uniform chroma is rejected without replacing the prior scale estimate");

        auto invalidScaleProfile = uniformScaleProfile;
        invalidScaleProfile.normalizedEnergy[2] = std::numeric_limits<float>::infinity();
        check(!estimateDiatonicScale(invalidScaleProfile, scale, scaleError),
              "non-finite chroma is rejected by scale estimation");
    }


    std::cerr << "[diag] section: Chord estimation distinguishes six chord qualities across all twelve roots." << std::endl;
    {
        using namespace kubilay::analysis;
        constexpr std::array<std::array<std::size_t, 3>, 6> chordIntervals = {{
            {{0, 4, 7}}, {{0, 3, 7}}, {{0, 3, 6}},
            {{0, 4, 8}}, {{0, 2, 7}}, {{0, 5, 7}}
        }};
        ChordEstimate chord;
        std::string chordError;
        for (std::size_t quality = 0; quality < chordIntervals.size(); ++quality) {
            for (std::size_t root = 0; root < 12; ++root) {
                PitchClassProfile fixture;
                fixture.analyzedFrameCount = 48;
                constexpr std::array<float, 3> toneEnergy = {{0.50f, 0.30f, 0.20f}};
                for (std::size_t tone = 0; tone < 3; ++tone)
                    fixture.normalizedEnergy[(root + chordIntervals[quality][tone]) % 12] =
                        toneEnergy[tone];
                const float total = 1.0f;
                for (auto& value : fixture.normalizedEnergy)
                    value /= total;

                check(estimateChord(fixture, chord, chordError) &&
                      chord.rootPitchClass == root &&
                      static_cast<std::size_t>(chord.quality) == quality,
                      "chord estimator identifies each synthetic root and quality");
            }
        }

        PitchClassProfile uniformChordProfile;
        uniformChordProfile.analyzedFrameCount = 32;
        uniformChordProfile.normalizedEnergy.fill(1.0f / 12.0f);
        const auto previousChordRoot = chord.rootPitchClass;
        check(!estimateChord(uniformChordProfile, chord, chordError) &&
              chord.rootPitchClass == previousChordRoot,
              "uniform chroma is rejected without replacing the prior chord estimate");

        PitchClassProfile emptyChordProfile;
        check(!estimateChord(emptyChordProfile, chord, chordError),
              "empty chroma profiles are rejected by chord estimation");

        auto invalidChordProfile = uniformChordProfile;
        invalidChordProfile.normalizedEnergy[4] = std::numeric_limits<float>::quiet_NaN();
        check(!estimateChord(invalidChordProfile, chord, chordError),
              "non-finite chroma is rejected by chord estimation");

        MonoAnalysisBuffer chordSequence;
        chordSequence.sampleRate = 8000.0;
        constexpr std::size_t chordWindowSamples = 4096;
        const std::array<std::array<int, 3>, 4> progressionNotes = {{
            {{60, 64, 67}}, {{65, 69, 72}}, {{65, 69, 72}}, {{67, 71, 74}}
        }};
        chordSequence.samples.resize(chordWindowSamples * progressionNotes.size());
        constexpr std::array<double, 3> chordAmplitudes = {{0.70, 0.55, 0.45}};
        for (std::size_t segment = 0; segment < progressionNotes.size(); ++segment) {
            for (std::size_t i = 0; i < chordWindowSamples; ++i) {
                const double time = static_cast<double>(i) / chordSequence.sampleRate;
                double sample = 0.0;
                for (std::size_t tone = 0; tone < 3; ++tone) {
                    const double frequency = 440.0 * std::pow(
                        2.0, (progressionNotes[segment][tone] - 69) / 12.0);
                    sample += chordAmplitudes[tone] *
                        std::sin(2.0 * 3.141592653589793 * frequency * time);
                }
                chordSequence.samples[segment * chordWindowSamples + i] =
                    static_cast<float>(sample);
            }
        }

        std::vector<ChordEvent> chordTimeline;
        check(transcribeChords(chordSequence, chordWindowSamples,
                               chordWindowSamples, chordTimeline, chordError) &&
              chordTimeline.size() == 3 &&
              chordTimeline[0].rootPitchClass == 0 &&
              chordTimeline[1].rootPitchClass == 5 &&
              chordTimeline[2].rootPitchClass == 7 &&
              chordTimeline[0].quality == ChordQuality::Major &&
              chordTimeline[1].quality == ChordQuality::Major &&
              chordTimeline[2].quality == ChordQuality::Major &&
              chordTimeline[1].analyzedWindowCount == 2 &&
              std::all_of(chordTimeline.begin(), chordTimeline.end(),
                  [](const ChordEvent& event) {
                      return std::isfinite(event.confidence) &&
                             event.confidence >= 0.0f && event.confidence <= 1.0f &&
                             std::isfinite(event.runnerUpMargin) &&
                             event.runnerUpMargin >= 0.0f &&
                             event.runnerUpMargin <= 1.0f;
                  }) &&
              chordTimeline.front().startTimeSeconds == 0.0 &&
              std::abs(chordTimeline.back().endTimeSeconds -
                       static_cast<double>(chordSequence.samples.size()) /
                           chordSequence.sampleRate) < 1.0e-9,
              "chord transcription creates an ordered progression and merges repeated adjacent chords");

        // A trailing fragment shorter than one full window is not analyzed.
        // The final event must stop at the end of the last complete window,
        // rather than claiming the unanalysed tail as part of that chord.
        MonoAnalysisBuffer chordWithPartialTail = chordSequence;
        chordWithPartialTail.samples.resize(
            chordSequence.samples.size() + chordWindowSamples / 2, 0.0f);
        std::vector<ChordEvent> partialTailTimeline;
        check(transcribeChords(chordWithPartialTail, chordWindowSamples,
                               chordWindowSamples, partialTailTimeline, chordError) &&
              partialTailTimeline.size() == 3 &&
              partialTailTimeline.back().rootPitchClass == 7 &&
              std::abs(partialTailTimeline.back().endTimeSeconds -
                  static_cast<double>(chordSequence.samples.size()) /
                      chordSequence.sampleRate) < 1.0e-9 &&
              partialTailTimeline.back().endTimeSeconds <
                  static_cast<double>(chordWithPartialTail.samples.size()) /
                      chordWithPartialTail.sampleRate,
              "chord transcription does not extend the final event through an unanalyzed partial tail");

        // A full silent window between two chords must remain a real gap;
        // equal chords on either side must not be merged across silence.
        MonoAnalysisBuffer separatedChords;
        separatedChords.sampleRate = chordSequence.sampleRate;
        separatedChords.samples.resize(chordWindowSamples * 3, 0.0f);
        for (std::size_t segment : {0u, 2u}) {
            const auto& notes = segment == 0 ? progressionNotes[0] : progressionNotes[3];
            for (std::size_t i = 0; i < chordWindowSamples; ++i) {
                const double time = static_cast<double>(i) / separatedChords.sampleRate;
                double sample = 0.0;
                for (const int midiNote : notes) {
                    const double frequency = 440.0 * std::pow(
                        2.0, (midiNote - 69) / 12.0);
                    sample += 0.45 * std::sin(
                        2.0 * 3.141592653589793 * frequency * time);
                }
                separatedChords.samples[segment * chordWindowSamples + i] =
                    static_cast<float>(sample);
            }
        }
        std::vector<ChordEvent> separatedTimeline;
        check(transcribeChords(separatedChords, chordWindowSamples,
                               chordWindowSamples, separatedTimeline, chordError) &&
              separatedTimeline.size() == 2 &&
              separatedTimeline[0].rootPitchClass == 0 &&
              separatedTimeline[1].rootPitchClass == 7 &&
              separatedTimeline[0].endTimeSeconds <=
                  separatedTimeline[1].startTimeSeconds &&
              separatedTimeline[0].analyzedWindowCount == 1 &&
              separatedTimeline[1].analyzedWindowCount == 1,
              "chord transcription preserves silent gaps instead of merging across them");

        // Overlapping windows must cover a sustained chord continuously and
        // merge every matching estimate into one correctly bounded event.
        MonoAnalysisBuffer overlappingChord;
        overlappingChord.sampleRate = chordSequence.sampleRate;
        overlappingChord.samples.resize(chordWindowSamples * 4);
        for (std::size_t i = 0; i < overlappingChord.samples.size(); ++i) {
            const double time = static_cast<double>(i) / overlappingChord.sampleRate;
            double sample = 0.0;
            for (const int midiNote : progressionNotes[0]) {
                const double frequency = 440.0 * std::pow(
                    2.0, (midiNote - 69) / 12.0);
                sample += 0.45 * std::sin(
                    2.0 * 3.141592653589793 * frequency * time);
            }
            overlappingChord.samples[i] = static_cast<float>(sample);
        }
        bool overlappingChordValid = true;
        for (const std::size_t hopSize : {1024u, 2048u}) {
            const std::size_t expectedWindows =
                1 + (overlappingChord.samples.size() - chordWindowSamples) / hopSize;
            std::vector<ChordEvent> overlappingTimeline;
            const bool timelineValid = transcribeChords(
                overlappingChord, chordWindowSamples, hopSize,
                overlappingTimeline, chordError) &&
                overlappingTimeline.size() == 1 &&
                overlappingTimeline.front().rootPitchClass == 0 &&
                overlappingTimeline.front().quality == ChordQuality::Major &&
                overlappingTimeline.front().analyzedWindowCount == expectedWindows &&
                overlappingTimeline.front().startTimeSeconds == 0.0 &&
                std::abs(overlappingTimeline.front().endTimeSeconds -
                    static_cast<double>(overlappingChord.samples.size()) /
                        overlappingChord.sampleRate) < 1.0e-9 &&
                std::isfinite(overlappingTimeline.front().confidence) &&
                overlappingTimeline.front().confidence >= 0.0f &&
                overlappingTimeline.front().confidence <= 1.0f &&
                std::isfinite(overlappingTimeline.front().runnerUpMargin) &&
                overlappingTimeline.front().runnerUpMargin >= 0.0f &&
                overlappingTimeline.front().runnerUpMargin <= 1.0f;
            overlappingChordValid = overlappingChordValid && timelineValid;
        }
        check(overlappingChordValid,
              "overlapping chord windows merge sustained harmony into one bounded event across hop sizes");

        // Overlapping windows must also stop at the final complete window
        // when a short, unanalysed fragment follows the clip's analyzed region.
        MonoAnalysisBuffer overlappingChordWithPartialTail = overlappingChord;
        overlappingChordWithPartialTail.samples.resize(
            overlappingChord.samples.size() + 900, 0.0f);
        std::vector<ChordEvent> overlappingPartialTailTimeline;
        const std::size_t expectedOverlappingWindows =
            1 + (overlappingChord.samples.size() - chordWindowSamples) / 1024;
        check(transcribeChords(overlappingChordWithPartialTail,
                               chordWindowSamples, 1024,
                               overlappingPartialTailTimeline, chordError) &&
              overlappingPartialTailTimeline.size() == 1 &&
              overlappingPartialTailTimeline.front().rootPitchClass == 0 &&
              overlappingPartialTailTimeline.front().analyzedWindowCount ==
                  expectedOverlappingWindows &&
              std::abs(overlappingPartialTailTimeline.front().endTimeSeconds -
                  static_cast<double>(overlappingChord.samples.size()) /
                      overlappingChord.sampleRate) < 1.0e-9 &&
              overlappingPartialTailTimeline.front().endTimeSeconds <
                  static_cast<double>(overlappingChordWithPartialTail.samples.size()) /
                      overlappingChordWithPartialTail.sampleRate,
              "overlapping chord transcription excludes a trailing fragment after the last complete window");

        // Vary both hop size and the length of the unanalysed tail. The final
        // event must always end at the last complete window, not at clip end.
        bool variedChordPartialTailsValid = true;
        const std::array<std::size_t, 2> partialTailHops = {{1024, 2048}};
        const std::array<std::size_t, 4> partialTailLengths = {{
            1, 511, 1023, 2047
        }};
        for (const auto hopSize : partialTailHops) {
            for (const auto tailLength : partialTailLengths) {
                MonoAnalysisBuffer variedTail = overlappingChord;
                variedTail.samples.resize(
                    overlappingChord.samples.size() + tailLength, 0.0f);
                std::vector<ChordEvent> variedTailTimeline;
                const std::size_t expectedWindows =
                    1 + (variedTail.samples.size() - chordWindowSamples) /
                        hopSize;
                const std::size_t lastWindowStart =
                    (expectedWindows - 1) * hopSize;
                const double expectedEnd =
                    static_cast<double>(lastWindowStart + chordWindowSamples) /
                    variedTail.sampleRate;
                const bool timelineValid = transcribeChords(
                    variedTail, chordWindowSamples, hopSize,
                    variedTailTimeline, chordError) &&
                    variedTailTimeline.size() == 1 &&
                    variedTailTimeline.front().rootPitchClass == 0 &&
                    variedTailTimeline.front().analyzedWindowCount ==
                        expectedWindows &&
                    std::abs(variedTailTimeline.front().endTimeSeconds -
                             expectedEnd) < 1.0e-9 &&
                    variedTailTimeline.front().endTimeSeconds <
                        static_cast<double>(variedTail.samples.size()) /
                            variedTail.sampleRate;
                variedChordPartialTailsValid =
                    variedChordPartialTailsValid && timelineValid;
            }
        }
        check(variedChordPartialTailsValid,
              "overlapping chord transcription bounds partial tails across hop sizes and tail lengths");

        // A sustained progression must remain time-ordered when analysis windows overlap
        // chord changes. Transition windows may be ambiguous, but all three stable
        // harmony regions must be represented without overlapping event timestamps.
        MonoAnalysisBuffer overlappingProgression;
        overlappingProgression.sampleRate = chordSequence.sampleRate;
        constexpr std::size_t windowsPerChord = 4;
        constexpr std::array<std::size_t, 3> progressionIndices = {{0, 1, 3}};
        overlappingProgression.samples.resize(
            chordWindowSamples * windowsPerChord * progressionIndices.size());
        for (std::size_t region = 0; region < progressionIndices.size(); ++region) {
            const auto& notes = progressionNotes[progressionIndices[region]];
            for (std::size_t i = 0; i < chordWindowSamples * windowsPerChord; ++i) {
                const double time = static_cast<double>(i) /
                                    overlappingProgression.sampleRate;
                double sample = 0.0;
                for (std::size_t tone = 0; tone < notes.size(); ++tone) {
                    const double frequency = 440.0 * std::pow(
                        2.0, (notes[tone] - 69) / 12.0);
                    sample += chordAmplitudes[tone] *
                        std::sin(2.0 * 3.141592653589793 * frequency * time);
                }
                overlappingProgression.samples[
                    region * chordWindowSamples * windowsPerChord + i] =
                    static_cast<float>(sample);
            }
        }
        bool overlappingProgressionValid = true;
        for (const std::size_t hopSize : {1024u, 2048u}) {
            std::vector<ChordEvent> progressionTimeline;
            const std::size_t expectedWindows =
                1 + (overlappingProgression.samples.size() - chordWindowSamples) /
                    hopSize;
            const bool transcribed = transcribeChords(
                overlappingProgression, chordWindowSamples, hopSize,
                progressionTimeline, chordError);
            bool timelineValid = transcribed && progressionTimeline.size() >= 3 &&
                progressionTimeline.front().rootPitchClass == 0 &&
                progressionTimeline.back().rootPitchClass == 7;
            bool foundF = false;
            std::size_t analyzedWindows = 0;
            for (std::size_t eventIndex = 0;
                 eventIndex < progressionTimeline.size(); ++eventIndex) {
                const auto& event = progressionTimeline[eventIndex];
                analyzedWindows += event.analyzedWindowCount;
                timelineValid = timelineValid &&
                    std::isfinite(event.startTimeSeconds) &&
                    std::isfinite(event.endTimeSeconds) &&
                    event.startTimeSeconds >= 0.0 &&
                    event.endTimeSeconds > event.startTimeSeconds &&
                    event.endTimeSeconds <=
                        static_cast<double>(overlappingProgression.samples.size()) /
                            overlappingProgression.sampleRate + 1.0e-9;
                if (event.rootPitchClass == 5)
                    foundF = true;
                if (eventIndex > 0)
                    timelineValid = timelineValid &&
                        progressionTimeline[eventIndex - 1].endTimeSeconds <=
                            event.startTimeSeconds + 1.0e-9;
            }
            timelineValid = timelineValid && foundF &&
                            analyzedWindows == expectedWindows;
            overlappingProgressionValid =
                overlappingProgressionValid && timelineValid;
        }
        check(overlappingProgressionValid,
              "overlapping chord progression windows preserve C-F-G order and bounded event timing across hop sizes");

        // A sustained silent region must remain a real timeline gap even when
        // chord analysis windows overlap both transitions into and out of silence.
        MonoAnalysisBuffer overlappingSeparatedChords;
        overlappingSeparatedChords.sampleRate = chordSequence.sampleRate;
        constexpr std::size_t separatedRegionSamples = chordWindowSamples * 4;
        overlappingSeparatedChords.samples.assign(
            separatedRegionSamples * 3, 0.0f);
        for (const std::size_t region : {0u, 2u}) {
            const auto& notes = region == 0 ? progressionNotes[0] : progressionNotes[3];
            for (std::size_t i = 0; i < separatedRegionSamples; ++i) {
                const double time = static_cast<double>(i) /
                                    overlappingSeparatedChords.sampleRate;
                double sample = 0.0;
                for (const int midiNote : notes) {
                    const double frequency = 440.0 * std::pow(
                        2.0, (midiNote - 69) / 12.0);
                    sample += 0.45 * std::sin(
                        2.0 * 3.141592653589793 * frequency * time);
                }
                overlappingSeparatedChords.samples[
                    region * separatedRegionSamples + i] =
                    static_cast<float>(sample);
            }
        }
        bool overlappingSilenceGapValid = true;
        for (const std::size_t hopSize : {1024u, 2048u}) {
            std::vector<ChordEvent> separatedOverlappingTimeline;
            const bool transcribed = transcribeChords(
                overlappingSeparatedChords, chordWindowSamples, hopSize,
                separatedOverlappingTimeline, chordError);
            bool foundC = false;
            bool foundG = false;
            double cEnd = 0.0;
            double gStart = 0.0;
            bool ordered = transcribed &&
                !separatedOverlappingTimeline.empty() &&
                separatedOverlappingTimeline.front().rootPitchClass == 0 &&
                separatedOverlappingTimeline.back().rootPitchClass == 7;
            for (std::size_t eventIndex = 0;
                 eventIndex < separatedOverlappingTimeline.size(); ++eventIndex) {
                const auto& event = separatedOverlappingTimeline[eventIndex];
                ordered = ordered &&
                    std::isfinite(event.startTimeSeconds) &&
                    std::isfinite(event.endTimeSeconds) &&
                    event.endTimeSeconds > event.startTimeSeconds &&
                    (eventIndex == 0 ||
                     separatedOverlappingTimeline[eventIndex - 1].endTimeSeconds <=
                         event.startTimeSeconds + 1.0e-9);
                if (event.rootPitchClass == 0 && !foundC) {
                    foundC = true;
                    cEnd = event.endTimeSeconds;
                }
                if (event.rootPitchClass == 7 && !foundG) {
                    foundG = true;
                    gStart = event.startTimeSeconds;
                }
            }
            const bool timelineValid = ordered && foundC && foundG &&
                gStart - cEnd > 0.25;
            overlappingSilenceGapValid =
                overlappingSilenceGapValid && timelineValid;
        }
        check(overlappingSilenceGapValid,
              "overlapping chord transcription preserves a sustained silent gap across hop sizes");

        std::vector<ChordEvent> preservedChordTimeline = {{
            1.0, 2.0, 9, ChordQuality::Minor, 0.8f, 3
        }};
        MonoAnalysisBuffer invalidChordAudio = chordSequence;
        invalidChordAudio.sampleRate = 0.0;
        check(!transcribeChords(invalidChordAudio, chordWindowSamples,
                                chordWindowSamples, preservedChordTimeline, chordError) &&
              preservedChordTimeline.size() == 1 &&
              preservedChordTimeline.front().rootPitchClass == 9,
              "invalid chord transcription input leaves the previous timeline unchanged");

        check(!transcribeChords(chordSequence, chordWindowSamples,
                                chordWindowSamples + 1, preservedChordTimeline, chordError) &&
              preservedChordTimeline.size() == 1 &&
              preservedChordTimeline.front().rootPitchClass == 9,
              "chord transcription rejects a hop larger than its window without replacing the previous timeline");

        check(!transcribeChords(chordSequence, chordWindowSamples - 1,
                                chordWindowSamples / 2, preservedChordTimeline, chordError) &&
              preservedChordTimeline.size() == 1 &&
              preservedChordTimeline.front().rootPitchClass == 9,
              "chord transcription rejects undersized windows without replacing the previous timeline");

        auto nonFiniteChordAudio = chordSequence;
        nonFiniteChordAudio.samples[chordWindowSamples / 2] =
            std::numeric_limits<float>::quiet_NaN();
        check(!transcribeChords(nonFiniteChordAudio, chordWindowSamples,
                                chordWindowSamples / 2, preservedChordTimeline, chordError) &&
              preservedChordTimeline.size() == 1 &&
              preservedChordTimeline.front().rootPitchClass == 9,
              "chord transcription rejects non-finite samples without replacing the previous timeline");

        MonoAnalysisBuffer silentChordAudio;
        silentChordAudio.sampleRate = 8000.0;
        silentChordAudio.samples.assign(chordWindowSamples, 0.0f);
        check(!transcribeChords(silentChordAudio, chordWindowSamples,
                                chordWindowSamples, preservedChordTimeline, chordError) &&
              preservedChordTimeline.size() == 1 &&
              preservedChordTimeline.front().rootPitchClass == 9,
              "silent chord transcription is rejected transactionally");
    }


    std::cerr << "[diag] section: Bass-register pitch estimation should identify low MIDI fundamentals." << std::endl;
    {
        using namespace kubilay::analysis;
        constexpr double sampleRate = 8000.0;
        BassPitchEstimate bass;
        std::string bassError;
        for (const int midiNote : {36, 43, 48, 52}) {
            MonoAnalysisBuffer bassSource;
            bassSource.sampleRate = sampleRate;
            bassSource.samples.resize(16384);
            const double frequency = 440.0 * std::pow(2.0, (midiNote - 69) / 12.0);
            for (std::size_t i = 0; i < bassSource.samples.size(); ++i) {
                const double time = static_cast<double>(i) / sampleRate;
                bassSource.samples[i] = static_cast<float>(
                    0.7 * std::sin(2.0 * 3.141592653589793 * frequency * time));
            }
            check(estimateBassPitch(bassSource, bass, bassError) &&
                  bass.midiNote == midiNote &&
                  std::abs(bass.frequencyHz - frequency) < 0.001 &&
                  bass.stableFrameRatio > 0.95f && bass.confidence > 0.9f &&
                  bass.analyzedFrameCount > 0,
                  "bass estimator identifies a synthetic low-register MIDI fundamental");
        }

        const auto previousBassNote = bass.midiNote;
        MonoAnalysisBuffer silentBass;
        silentBass.sampleRate = sampleRate;
        silentBass.samples.assign(8192, 0.0f);
        check(!estimateBassPitch(silentBass, bass, bassError) &&
              bass.midiNote == previousBassNote,
              "silent bass input is rejected without replacing the previous estimate");

        auto invalidBass = silentBass;
        invalidBass.samples[100] = std::numeric_limits<float>::quiet_NaN();
        check(!estimateBassPitch(invalidBass, bass, bassError) &&
              bass.midiNote == previousBassNote,
              "non-finite bass input is rejected without replacing the previous estimate");

        MonoAnalysisBuffer shortBass;
        shortBass.sampleRate = sampleRate;
        shortBass.samples.assign(2048, 0.1f);
        check(!estimateBassPitch(shortBass, bass, bassError),
              "bass estimator rejects audio shorter than one analysis window");

        MonoAnalysisBuffer changingBass;
        changingBass.sampleRate = sampleRate;
        changingBass.samples.resize(32768);
        const double lowFrequency = 440.0 * std::pow(2.0, (36 - 69) / 12.0);
        const double highFrequency = 440.0 * std::pow(2.0, (48 - 69) / 12.0);
        for (std::size_t i = 0; i < changingBass.samples.size(); ++i) {
            const double frequency = i < changingBass.samples.size() / 2
                ? lowFrequency : highFrequency;
            changingBass.samples[i] = static_cast<float>(
                0.7 * std::sin(2.0 * 3.141592653589793 * frequency *
                               static_cast<double>(i) / sampleRate));
        }
        check(estimateBassPitch(changingBass, bass, bassError) &&
              bass.stableFrameRatio < 0.75f && bass.confidence < 0.75f,
              "bass confidence is reduced when the strongest note changes across frames");

        MonoAnalysisBuffer quietBass;
        quietBass.sampleRate = sampleRate;
        quietBass.samples.resize(16384);
        const double quietFrequency = 440.0 * std::pow(2.0, (43 - 69) / 12.0);
        for (std::size_t i = 0; i < quietBass.samples.size(); ++i) {
            const double time = static_cast<double>(i) / sampleRate;
            quietBass.samples[i] = static_cast<float>(
                0.08 * std::sin(2.0 * 3.141592653589793 * quietFrequency * time));
        }
        check(estimateBassPitch(quietBass, bass, bassError) && bass.midiNote == 43 &&
              bass.stableFrameRatio > 0.95f,
              "bass pitch estimation remains stable at lower input amplitude");

        MonoAnalysisBuffer highFrequencyOnlyBass;
        highFrequencyOnlyBass.sampleRate = sampleRate;
        highFrequencyOnlyBass.samples.resize(16384);
        for (std::size_t i = 0; i < highFrequencyOnlyBass.samples.size(); ++i) {
            const double time = static_cast<double>(i) / sampleRate;
            highFrequencyOnlyBass.samples[i] = static_cast<float>(
                0.7 * std::sin(2.0 * 3.141592653589793 * 1200.0 * time));
        }
        check(!estimateBassPitch(highFrequencyOnlyBass, bass, bassError),
              "bass estimator rejects signals with no meaningful energy in its supported register");

        MonoAnalysisBuffer highFrequencyInterferenceBass;
        highFrequencyInterferenceBass.sampleRate = sampleRate;
        highFrequencyInterferenceBass.samples.resize(16384);
        const double inBandFrequency = 440.0 * std::pow(2.0, (40 - 69) / 12.0);
        for (std::size_t i = 0; i < highFrequencyInterferenceBass.samples.size(); ++i) {
            const double time = static_cast<double>(i) / sampleRate;
            highFrequencyInterferenceBass.samples[i] = static_cast<float>(
                0.55 * std::sin(2.0 * 3.141592653589793 * inBandFrequency * time) +
                0.25 * std::sin(2.0 * 3.141592653589793 * 1200.0 * time));
        }
        check(estimateBassPitch(highFrequencyInterferenceBass, bass, bassError) &&
              bass.midiNote == 40,
              "bass estimator retains a valid low note when higher-frequency interference is present");

        MonoAnalysisBuffer dcOnlyBass;
        dcOnlyBass.sampleRate = sampleRate;
        dcOnlyBass.samples.assign(16384, 0.35f);
        check(!estimateBassPitch(dcOnlyBass, bass, bassError),
              "bass estimator rejects a DC offset instead of reporting a false low note");

        MonoAnalysisBuffer dcOffsetBass;
        dcOffsetBass.sampleRate = sampleRate;
        dcOffsetBass.samples.resize(16384);
        const double dcOffsetFrequency = 440.0 * std::pow(2.0, (40 - 69) / 12.0);
        for (std::size_t i = 0; i < dcOffsetBass.samples.size(); ++i) {
            const double time = static_cast<double>(i) / sampleRate;
            dcOffsetBass.samples[i] = static_cast<float>(
                0.35 + 0.55 * std::sin(2.0 * 3.141592653589793 *
                                       dcOffsetFrequency * time));
        }
        check(estimateBassPitch(dcOffsetBass, bass, bassError) && bass.midiNote == 40,
              "bass estimator preserves a real bass fundamental over a DC offset");

        MonoAnalysisBuffer noisyBass;
        noisyBass.sampleRate = sampleRate;
        noisyBass.samples.resize(16384);
        const double noisyFrequency = 440.0 * std::pow(2.0, (40 - 69) / 12.0);
        for (std::size_t i = 0; i < noisyBass.samples.size(); ++i) {
            const double time = static_cast<double>(i) / sampleRate;
            noisyBass.samples[i] = static_cast<float>(
                0.55 * std::sin(2.0 * 3.141592653589793 * noisyFrequency * time) +
                0.10 * std::sin(2.0 * 3.141592653589793 * 137.0 * time) +
                0.06 * std::sin(2.0 * 3.141592653589793 * 311.0 * time));
        }
        check(estimateBassPitch(noisyBass, bass, bassError) && bass.midiNote == 40,
              "bass estimator preserves the fundamental in the presence of moderate inharmonic interference");

        // Real bass performances are rarely perfectly static: verify that mild
        // musical vibrato and a stronger second harmonic do not shift the note.
        MonoAnalysisBuffer vibratoBass;
        vibratoBass.sampleRate = sampleRate;
        vibratoBass.samples.resize(16384);
        const double vibratoFrequency = 440.0 * std::pow(2.0, (40 - 69) / 12.0);
        const double vibratoDepthRadians = vibratoFrequency *
            (std::pow(2.0, 15.0 / 1200.0) - 1.0) / 5.0;
        for (std::size_t i = 0; i < vibratoBass.samples.size(); ++i) {
            const double time = static_cast<double>(i) / sampleRate;
            const double phase = 2.0 * 3.141592653589793 * vibratoFrequency * time +
                vibratoDepthRadians * std::sin(2.0 * 3.141592653589793 * 5.0 * time);
            vibratoBass.samples[i] = static_cast<float>(
                0.45 * std::sin(phase) +
                0.62 * std::sin(2.0 * phase) +
                0.12 * std::sin(3.0 * phase));
        }
        check(estimateBassPitch(vibratoBass, bass, bassError) && bass.midiNote == 40,
              "bass estimator retains the nearest MIDI note under mild vibrato and stronger upper harmonics");

        // Hard clipping introduces strong odd harmonics, as can happen on
        // overloaded bass recordings and distorted instrument chains.
        MonoAnalysisBuffer clippedBass;
        clippedBass.sampleRate = sampleRate;
        clippedBass.samples.resize(16384);
        const double clippedFrequency = 440.0 * std::pow(2.0, (40 - 69) / 12.0);
        for (std::size_t i = 0; i < clippedBass.samples.size(); ++i) {
            const double time = static_cast<double>(i) / sampleRate;
            const double raw = 0.9 * std::sin(
                2.0 * 3.141592653589793 * clippedFrequency * time);
            clippedBass.samples[i] = static_cast<float>(std::clamp(raw, -0.35, 0.35));
        }
        check(estimateBassPitch(clippedBass, bass, bassError) && bass.midiNote == 40,
              "bass estimator retains the fundamental in a hard-clipped bass waveform");

        MonoAnalysisBuffer highRateBass;
        highRateBass.sampleRate = 48000.0;
        highRateBass.samples.resize(16384);
        const double lowNoteFrequency = 440.0 * std::pow(2.0, (29 - 69) / 12.0);
        for (std::size_t i = 0; i < highRateBass.samples.size(); ++i) {
            const double time = static_cast<double>(i) / highRateBass.sampleRate;
            highRateBass.samples[i] = static_cast<float>(
                0.6 * std::sin(2.0 * 3.141592653589793 * lowNoteFrequency * time));
        }
        check(estimateBassPitch(highRateBass, bass, bassError) && bass.midiNote == 29,
              "bass estimator separates adjacent low notes at a 48 kHz sample rate");

        // Higher sample rates need longer windows to preserve low-bass frequency
        // resolution; verify neighboring notes across the lower register.
        for (const int midiNote : {28, 29, 30}) {
            MonoAnalysisBuffer adaptiveBass;
            adaptiveBass.sampleRate = 48000.0;
            adaptiveBass.samples.resize(48000);
            const double adaptiveFrequency = 440.0 *
                std::pow(2.0, (midiNote - 69) / 12.0);
            for (std::size_t i = 0; i < adaptiveBass.samples.size(); ++i) {
                const double time = static_cast<double>(i) / adaptiveBass.sampleRate;
                adaptiveBass.samples[i] = static_cast<float>(
                    0.65 * std::sin(2.0 * 3.141592653589793 *
                                   adaptiveFrequency * time));
            }
            check(estimateBassPitch(adaptiveBass, bass, bassError) &&
                  bass.midiNote == midiNote,
                  "adaptive bass window resolves neighboring low notes at 48 kHz");
        }

        // Standard CD sample rate must preserve neighboring low-bass pitches.
        for (const int midiNote : {28, 29, 30}) {
            MonoAnalysisBuffer cdRateBass;
            cdRateBass.sampleRate = 44100.0;
            cdRateBass.samples.resize(44100);
            const double cdRateFrequency = 440.0 *
                std::pow(2.0, (midiNote - 69) / 12.0);
            for (std::size_t i = 0; i < cdRateBass.samples.size(); ++i) {
                const double time = static_cast<double>(i) / cdRateBass.sampleRate;
                cdRateBass.samples[i] = static_cast<float>(
                    0.65 * std::sin(2.0 * 3.141592653589793 *
                                   cdRateFrequency * time));
            }
            check(estimateBassPitch(cdRateBass, bass, bassError) &&
                  bass.midiNote == midiNote,
                  "adaptive bass window resolves neighboring low notes at 44.1 kHz");
        }

        // The common 48 kHz production rate must retain adjacent low-bass pitch resolution.
        for (const int midiNote : {28, 29, 30}) {
            MonoAnalysisBuffer studioRateBass;
            studioRateBass.sampleRate = 48000.0;
            studioRateBass.samples.resize(24000);
            const double studioRateFrequency = 440.0 *
                std::pow(2.0, (midiNote - 69) / 12.0);
            for (std::size_t i = 0; i < studioRateBass.samples.size(); ++i) {
                const double time = static_cast<double>(i) / studioRateBass.sampleRate;
                studioRateBass.samples[i] = static_cast<float>(
                    0.65 * std::sin(2.0 * 3.141592653589793 *
                                   studioRateFrequency * time));
            }
            check(estimateBassPitch(studioRateBass, bass, bassError) &&
                  bass.midiNote == midiNote,
                  "adaptive bass window resolves neighboring low notes at 48 kHz");
        }

        // 96 kHz sessions must retain low-bass resolution within the bounded analysis window.
        for (const int midiNote : {28, 29, 30}) {
            MonoAnalysisBuffer highStudioRateBass;
            highStudioRateBass.sampleRate = 96000.0;
            highStudioRateBass.samples.resize(48000);
            const double highStudioRateFrequency = 440.0 *
                std::pow(2.0, (midiNote - 69) / 12.0);
            for (std::size_t i = 0; i < highStudioRateBass.samples.size(); ++i) {
                const double time = static_cast<double>(i) / highStudioRateBass.sampleRate;
                highStudioRateBass.samples[i] = static_cast<float>(
                    0.65 * std::sin(2.0 * 3.141592653589793 *
                                   highStudioRateFrequency * time));
            }
            check(estimateBassPitch(highStudioRateBass, bass, bassError) &&
                  bass.midiNote == midiNote,
                  "adaptive bass window resolves neighboring low notes at 96 kHz");
        }

        // Lower common sample rates must retain adjacent low-bass pitch resolution.
        for (const int midiNote : {28, 29, 30}) {
            MonoAnalysisBuffer lowRateBass;
            lowRateBass.sampleRate = 32000.0;
            lowRateBass.samples.resize(32000);
            const double lowRateFrequency = 440.0 *
                std::pow(2.0, (midiNote - 69) / 12.0);
            for (std::size_t i = 0; i < lowRateBass.samples.size(); ++i) {
                const double time = static_cast<double>(i) / lowRateBass.sampleRate;
                lowRateBass.samples[i] = static_cast<float>(
                    0.65 * std::sin(2.0 * 3.141592653589793 *
                                   lowRateFrequency * time));
            }
            check(estimateBassPitch(lowRateBass, bass, bassError) &&
                  bass.midiNote == midiNote,
                  "adaptive bass window resolves neighboring low notes at 32 kHz");
        }

        // Half-rate audio must still resolve neighboring low-bass pitches.
        for (const int midiNote : {28, 29, 30}) {
            MonoAnalysisBuffer halfRateBass;
            halfRateBass.sampleRate = 22050.0;
            halfRateBass.samples.resize(22050);
            const double halfRateFrequency = 440.0 *
                std::pow(2.0, (midiNote - 69) / 12.0);
            for (std::size_t i = 0; i < halfRateBass.samples.size(); ++i) {
                const double time = static_cast<double>(i) / halfRateBass.sampleRate;
                halfRateBass.samples[i] = static_cast<float>(
                    0.65 * std::sin(2.0 * 3.141592653589793 *
                                   halfRateFrequency * time));
            }
            check(estimateBassPitch(halfRateBass, bass, bassError) &&
                  bass.midiNote == midiNote,
                  "adaptive bass window resolves neighboring low notes at 22.05 kHz");
        }

        // 16 kHz audio must retain adjacent low-bass pitch resolution.
        for (const int midiNote : {28, 29, 30}) {
            MonoAnalysisBuffer compactRateBass;
            compactRateBass.sampleRate = 16000.0;
            compactRateBass.samples.resize(16000);
            const double compactRateFrequency = 440.0 *
                std::pow(2.0, (midiNote - 69) / 12.0);
            for (std::size_t i = 0; i < compactRateBass.samples.size(); ++i) {
                const double time = static_cast<double>(i) / compactRateBass.sampleRate;
                compactRateBass.samples[i] = static_cast<float>(
                    0.65 * std::sin(2.0 * 3.141592653589793 *
                                   compactRateFrequency * time));
            }
            check(estimateBassPitch(compactRateBass, bass, bassError) &&
                  bass.midiNote == midiNote,
                  "adaptive bass window resolves neighboring low notes at 16 kHz");
        }
        // 8 kHz audio must still resolve neighboring low-bass pitches.
        for (const int midiNote : {28, 29, 30}) {
            MonoAnalysisBuffer narrowRateBass;
            narrowRateBass.sampleRate = 8000.0;
            narrowRateBass.samples.resize(8192);
            const double narrowRateFrequency = 440.0 *
                std::pow(2.0, (midiNote - 69) / 12.0);
            for (std::size_t i = 0; i < narrowRateBass.samples.size(); ++i) {
                const double time = static_cast<double>(i) / narrowRateBass.sampleRate;
                narrowRateBass.samples[i] = static_cast<float>(
                    0.65 * std::sin(2.0 * 3.141592653589793 *
                                   narrowRateFrequency * time));
            }
            check(estimateBassPitch(narrowRateBass, bass, bassError) &&
                  bass.midiNote == midiNote,
                  "adaptive bass window resolves neighboring low notes at 8 kHz");
        }

        MonoAnalysisBuffer harmonicBass;
        harmonicBass.sampleRate = sampleRate;
        harmonicBass.samples.resize(16384);
        const double harmonicFundamental = 440.0 * std::pow(2.0, (36 - 69) / 12.0);
        for (std::size_t i = 0; i < harmonicBass.samples.size(); ++i) {
            const double time = static_cast<double>(i) / sampleRate;
            harmonicBass.samples[i] = static_cast<float>(
                0.22 * std::sin(2.0 * 3.141592653589793 * harmonicFundamental * time) +
                0.85 * std::sin(2.0 * 3.141592653589793 * harmonicFundamental * 2.0 * time) +
                0.30 * std::sin(2.0 * 3.141592653589793 * harmonicFundamental * 3.0 * time));
        }
        check(estimateBassPitch(harmonicBass, bass, bassError) && bass.midiNote == 36,
              "bass estimator recovers a fundamental when its second harmonic is stronger");

        MonoAnalysisBuffer missingFundamentalBass;
        missingFundamentalBass.sampleRate = sampleRate;
        missingFundamentalBass.samples.resize(16384);
        const double missingFundamental = 440.0 * std::pow(2.0, (36 - 69) / 12.0);
        for (std::size_t i = 0; i < missingFundamentalBass.samples.size(); ++i) {
            const double time = static_cast<double>(i) / sampleRate;
            missingFundamentalBass.samples[i] = static_cast<float>(
                0.70 * std::sin(2.0 * 3.141592653589793 *
                               missingFundamental * 2.0 * time) +
                0.70 * std::sin(2.0 * 3.141592653589793 *
                               missingFundamental * 3.0 * time));
        }
        check(estimateBassPitch(missingFundamentalBass, bass, bassError) &&
              bass.midiNote == 36,
              "bass estimator reconstructs a missing fundamental from upper harmonics");

        MonoAnalysisBuffer octaveBass;
        octaveBass.sampleRate = sampleRate;
        octaveBass.samples.resize(16384);
        const double octaveFrequency = 440.0 * std::pow(2.0, (48 - 69) / 12.0);
        for (std::size_t i = 0; i < octaveBass.samples.size(); ++i) {
            const double time = static_cast<double>(i) / sampleRate;
            octaveBass.samples[i] = static_cast<float>(
                0.85 * std::sin(2.0 * 3.141592653589793 * octaveFrequency * time));
        }
        check(estimateBassPitch(octaveBass, bass, bassError) && bass.midiNote == 48,
              "bass estimator does not mistake a strong note for its sub-octave harmonic");

        MonoAnalysisBuffer competingBass;
        competingBass.sampleRate = sampleRate;
        competingBass.samples.resize(16384);
        const double dominantBassFrequency = 440.0 *
            std::pow(2.0, (40 - 69) / 12.0);
        const double secondaryBassFrequency = 440.0 *
            std::pow(2.0, (45 - 69) / 12.0);
        for (std::size_t i = 0; i < competingBass.samples.size(); ++i) {
            const double time = static_cast<double>(i) / sampleRate;
            competingBass.samples[i] = static_cast<float>(
                0.60 * std::sin(2.0 * 3.141592653589793 *
                               dominantBassFrequency * time) +
                0.18 * std::sin(2.0 * 3.141592653589793 *
                               secondaryBassFrequency * time));
        }
        check(estimateBassPitch(competingBass, bass, bassError) &&
              bass.midiNote == 40,
              "bass estimator tracks the dominant note when a weaker independent bass note is present");

        MonoAnalysisBuffer transientBass;
        transientBass.sampleRate = sampleRate;
        transientBass.samples.resize(32768);
        const double transientFrequency = 440.0 *
            std::pow(2.0, (48 - 69) / 12.0);
        for (std::size_t i = 0; i < transientBass.samples.size(); ++i) {
            const double time = static_cast<double>(i) / sampleRate;
            const bool transient = i < 3200;
            const double frequency = transient ? transientFrequency : dominantBassFrequency;
            const double amplitude = transient ? 0.55 : 0.30;
            transientBass.samples[i] = static_cast<float>(
                amplitude * std::sin(2.0 * 3.141592653589793 * frequency * time));
        }
        check(estimateBassPitch(transientBass, bass, bassError) &&
              bass.midiNote == 40,
              "bass estimator favors a sustained bass note over a brief stronger low-frequency transient");


        // A changing bass line should produce separate events and merge repeated notes.
        MonoAnalysisBuffer bassSequence;
        bassSequence.sampleRate = sampleRate;
        constexpr std::size_t bassWindowSamples = 22050;
        const std::array<int, 4> bassSequenceNotes = {{40, 43, 43, 40}};
        bassSequence.samples.resize(bassWindowSamples * bassSequenceNotes.size());
        for (std::size_t segment = 0; segment < bassSequenceNotes.size(); ++segment) {
            const double frequency = 440.0 * std::pow(
                2.0, (bassSequenceNotes[segment] - 69) / 12.0);
            for (std::size_t i = 0; i < bassWindowSamples; ++i) {
                const double time = static_cast<double>(i) / sampleRate;
                bassSequence.samples[segment * bassWindowSamples + i] =
                    static_cast<float>(0.65 * std::sin(2.0 * 3.141592653589793 *
                                                       frequency * time));
            }
        }
        std::vector<BassNoteEvent> bassTimeline;
        check(transcribeBassNotes(bassSequence, bassWindowSamples, bassWindowSamples,
                                  bassTimeline, bassError) &&
              bassTimeline.size() == 3 &&
              bassTimeline[0].midiNote == 40 &&
              bassTimeline[1].midiNote == 43 &&
              bassTimeline[1].analyzedWindowCount == 2 &&
              bassTimeline[2].midiNote == 40 &&
              bassTimeline[0].startTimeSeconds < bassTimeline[1].startTimeSeconds &&
              bassTimeline[1].endTimeSeconds <= bassTimeline[2].endTimeSeconds,
              "bass transcription creates an ordered note timeline and merges repeated notes");

        // A one-window passing note between sustained notes must remain visible
        // in the timeline rather than being smoothed away by neighboring windows.
        MonoAnalysisBuffer shortTransitionBass;
        shortTransitionBass.sampleRate = sampleRate;
        const std::array<int, 3> shortTransitionNotes = {{40, 43, 40}};
        shortTransitionBass.samples.resize(bassWindowSamples * shortTransitionNotes.size());
        for (std::size_t segment = 0; segment < shortTransitionNotes.size(); ++segment) {
            const double frequency = 440.0 * std::pow(
                2.0, (shortTransitionNotes[segment] - 69) / 12.0);
            for (std::size_t i = 0; i < bassWindowSamples; ++i) {
                const double time = static_cast<double>(i) / sampleRate;
                shortTransitionBass.samples[segment * bassWindowSamples + i] =
                    static_cast<float>(0.65 * std::sin(
                        2.0 * 3.141592653589793 * frequency * time));
            }
        }
        std::vector<BassNoteEvent> shortTransitionTimeline;
        check(transcribeBassNotes(shortTransitionBass, bassWindowSamples,
                                  bassWindowSamples / 2, shortTransitionTimeline,
                                  bassError) &&
              shortTransitionTimeline.size() >= 3 &&
              shortTransitionTimeline.front().midiNote == 40 &&
              std::any_of(shortTransitionTimeline.begin(), shortTransitionTimeline.end(),
                  [](const BassNoteEvent& event) { return event.midiNote == 43; }) &&
              shortTransitionTimeline.back().midiNote == 40,
              "bass transcription retains a one-window passing note between sustained notes");

        // Repeat the short passing-note check with progressively smaller hop
        // sizes. A denser analysis grid must not erase or reorder the transition.
        const std::array<std::size_t, 3> shortTransitionHopSizes = {{
            bassWindowSamples / 4,
            bassWindowSamples / 3,
            bassWindowSamples / 2
        }};
        for (const auto hopSize : shortTransitionHopSizes) {
            std::vector<BassNoteEvent> hopSizeTimeline;
            const bool transcribed = transcribeBassNotes(
                shortTransitionBass, bassWindowSamples, hopSize,
                hopSizeTimeline, bassError);
            check(transcribed &&
                  hopSizeTimeline.size() >= 3 &&
                  hopSizeTimeline.front().midiNote == 40 &&
                  std::any_of(hopSizeTimeline.begin(), hopSizeTimeline.end(),
                      [](const BassNoteEvent& event) { return event.midiNote == 43; }) &&
                  hopSizeTimeline.back().midiNote == 40,
                  "short bass passing note remains ordered across multiple hop sizes");
        }

        // Event timing should remain bounded and comparable when the same
        // continuous bass phrase is analyzed with different hop sizes.
        std::array<double, 3> passingNoteDurations = {};
        const double shortTransitionDuration =
            static_cast<double>(shortTransitionBass.samples.size()) / sampleRate;
        const double shortTransitionSegmentDuration =
            static_cast<double>(bassWindowSamples) / sampleRate;
        for (std::size_t hopIndex = 0;
             hopIndex < shortTransitionHopSizes.size(); ++hopIndex) {
            std::vector<BassNoteEvent> timingTimeline;
            const auto hopSize = shortTransitionHopSizes[hopIndex];
            const bool transcribed = transcribeBassNotes(
                shortTransitionBass, bassWindowSamples, hopSize,
                timingTimeline, bassError);
            bool validTiming = transcribed && !timingTimeline.empty();
            double passingDuration = 0.0;
            double previousEnd = 0.0;
            for (std::size_t eventIndex = 0;
                 validTiming && eventIndex < timingTimeline.size(); ++eventIndex) {
                const auto& event = timingTimeline[eventIndex];
                validTiming = std::isfinite(event.startTimeSeconds) &&
                    std::isfinite(event.endTimeSeconds) &&
                    event.startTimeSeconds >= 0.0 &&
                    event.endTimeSeconds > event.startTimeSeconds &&
                    event.endTimeSeconds <= shortTransitionDuration + 1.0e-9 &&
                    (eventIndex == 0 ||
                     event.startTimeSeconds >= previousEnd - 1.0e-9);
                if (event.midiNote == 43)
                    passingDuration += event.endTimeSeconds - event.startTimeSeconds;
                previousEnd = event.endTimeSeconds;
            }
            validTiming = validTiming &&
                std::abs(timingTimeline.front().startTimeSeconds) < 1.0e-9 &&
                std::abs(timingTimeline.back().endTimeSeconds -
                         shortTransitionDuration) < 1.0e-9 &&
                passingDuration > 0.0 &&
                passingDuration < shortTransitionDuration;
            passingNoteDurations[hopIndex] = passingDuration;
            check(validTiming,
                  "bass event timing stays finite, ordered, positive, and within clip boundaries across hop sizes");
        }
        const auto passingDurationBounds = std::minmax_element(
            passingNoteDurations.begin(), passingNoteDurations.end());
        check(*passingDurationBounds.second - *passingDurationBounds.first <=
                  shortTransitionSegmentDuration,
              "passing bass-note duration remains consistent within one analysis window across hop sizes");

        std::vector<BassNoteEvent> overlappedBassTimeline;
        check(transcribeBassNotes(bassSequence, bassWindowSamples,
                                  bassWindowSamples / 2, overlappedBassTimeline,
                                  bassError) &&
              !overlappedBassTimeline.empty() &&
              overlappedBassTimeline.front().startTimeSeconds == 0.0 &&
              std::abs(overlappedBassTimeline.back().endTimeSeconds -
                       static_cast<double>(bassSequence.samples.size()) / sampleRate) < 1.0e-9 &&
              std::all_of(overlappedBassTimeline.begin(), overlappedBassTimeline.end(),
                  [](const BassNoteEvent& event) {
                      return event.startTimeSeconds <= event.endTimeSeconds;
                  }) &&
              std::adjacent_find(overlappedBassTimeline.begin(), overlappedBassTimeline.end(),
                  [](const BassNoteEvent& left, const BassNoteEvent& right) {
                      return left.endTimeSeconds > right.startTimeSeconds + 1.0e-9;
                  }) == overlappedBassTimeline.end(),
              "overlapping bass analysis windows produce non-overlapping hop-aligned event regions");

        // The final complete window must own the remaining clip tail even when
        // the source length is not an exact multiple of the hop size.
        MonoAnalysisBuffer unalignedBass = bassSequence;
        const double finalBassFrequency = 440.0 * std::pow(2.0, (40 - 69) / 12.0);
        const std::size_t extraTailSamples = bassWindowSamples / 7;
        const std::size_t originalSampleCount = unalignedBass.samples.size();
        unalignedBass.samples.resize(originalSampleCount + extraTailSamples);
        for (std::size_t i = originalSampleCount; i < unalignedBass.samples.size(); ++i) {
            const double time = static_cast<double>(i) / sampleRate;
            unalignedBass.samples[i] = static_cast<float>(
                0.65 * std::sin(2.0 * 3.141592653589793 * finalBassFrequency * time));
        }
        std::vector<BassNoteEvent> unalignedBassTimeline;
        check(transcribeBassNotes(unalignedBass, bassWindowSamples,
                                  bassWindowSamples / 2, unalignedBassTimeline,
                                  bassError) &&
              !unalignedBassTimeline.empty() &&
              std::abs(unalignedBassTimeline.back().endTimeSeconds -
                       static_cast<double>(unalignedBass.samples.size()) / sampleRate) < 1.0e-9,
              "bass transcription extends its final hop region to a non-hop-aligned clip boundary");

        // Repeated pitches separated by a sufficiently long silent gap must
        // remain distinct events instead of being merged across the silence.
        MonoAnalysisBuffer separatedBass;
        separatedBass.sampleRate = sampleRate;
        const std::size_t noteRegionSamples = bassWindowSamples * 2;
        const std::size_t silentRegionSamples = bassWindowSamples * 4;
        separatedBass.samples.assign(noteRegionSamples + silentRegionSamples +
                                     noteRegionSamples, 0.0f);
        const double repeatedBassFrequency =
            440.0 * std::pow(2.0, (40 - 69) / 12.0);
        for (std::size_t i = 0; i < noteRegionSamples; ++i) {
            const double time = static_cast<double>(i) / sampleRate;
            const float value = static_cast<float>(
                0.65 * std::sin(2.0 * 3.141592653589793 *
                                repeatedBassFrequency * time));
            separatedBass.samples[i] = value;
            separatedBass.samples[noteRegionSamples + silentRegionSamples + i] =
                value;
        }
        std::vector<BassNoteEvent> separatedBassTimeline;
        check(transcribeBassNotes(separatedBass, bassWindowSamples,
                                  bassWindowSamples / 2, separatedBassTimeline,
                                  bassError) &&
              separatedBassTimeline.size() == 2 &&
              separatedBassTimeline[0].midiNote == 40 &&
              separatedBassTimeline[1].midiNote == 40 &&
              separatedBassTimeline[0].endTimeSeconds <
                  separatedBassTimeline[1].startTimeSeconds,
              "bass transcription keeps identical notes separate across a silent gap");

        // The measured silent gap between repeated notes should remain
        // stable when the analysis hop becomes denser.
        const std::array<std::size_t, 3> separatedHopSizes = {{
            bassWindowSamples / 4,
            bassWindowSamples / 3,
            bassWindowSamples / 2
        }};
        std::array<double, 3> measuredSilentGaps = {};
        const double separatedClipDuration =
            static_cast<double>(separatedBass.samples.size()) / sampleRate;
        for (std::size_t hopIndex = 0;
             hopIndex < separatedHopSizes.size(); ++hopIndex) {
            std::vector<BassNoteEvent> timingTimeline;
            const bool transcribed = transcribeBassNotes(
                separatedBass, bassWindowSamples, separatedHopSizes[hopIndex],
                timingTimeline, bassError);
            const bool hasTwoSeparatedNotes = transcribed &&
                timingTimeline.size() == 2 &&
                timingTimeline[0].midiNote == 40 &&
                timingTimeline[1].midiNote == 40 &&
                timingTimeline[0].startTimeSeconds == 0.0 &&
                timingTimeline[0].endTimeSeconds <
                    timingTimeline[1].startTimeSeconds &&
                std::abs(timingTimeline.back().endTimeSeconds -
                         separatedClipDuration) < 1.0e-9;
            double silentGap = 0.0;
            if (hasTwoSeparatedNotes)
                silentGap = timingTimeline[1].startTimeSeconds -
                            timingTimeline[0].endTimeSeconds;
            measuredSilentGaps[hopIndex] = silentGap;
            check(hasTwoSeparatedNotes && silentGap > 0.0,
                  "silent bass gap remains a positive interval across hop sizes");
        }
        const auto silentGapBounds = std::minmax_element(
            measuredSilentGaps.begin(), measuredSilentGaps.end());
        check(*silentGapBounds.second - *silentGapBounds.first <=
                  static_cast<double>(bassWindowSamples) / sampleRate,
              "measured silent-gap duration remains consistent within one analysis window across hop sizes");

        // Low-level deterministic noise in the silent region must not create a
        // phantom bass event or merge two repeated notes into one.
        MonoAnalysisBuffer noisySeparatedBass = separatedBass;
        std::uint32_t silentNoiseState = 0x2468ACE1u;
        const std::size_t noisyGapBegin = noteRegionSamples;
        const std::size_t noisyGapEnd = noteRegionSamples + silentRegionSamples;
        for (std::size_t i = noisyGapBegin; i < noisyGapEnd; ++i) {
            silentNoiseState = silentNoiseState * 1664525u + 1013904223u;
            const double noise =
                (static_cast<double>((silentNoiseState >> 8) & 0xFFFFu) /
                     32767.5 - 1.0) * 0.0015;
            noisySeparatedBass.samples[i] = static_cast<float>(noise);
        }

        bool noisySilentGapValid = true;
        for (const auto hopSize : separatedHopSizes) {
            std::vector<BassNoteEvent> noisyGapTimeline;
            const bool transcribed = transcribeBassNotes(
                noisySeparatedBass, bassWindowSamples, hopSize,
                noisyGapTimeline, bassError);
            const bool remainsSeparated = transcribed &&
                noisyGapTimeline.size() == 2 &&
                noisyGapTimeline[0].midiNote == 40 &&
                noisyGapTimeline[1].midiNote == 40 &&
                noisyGapTimeline[0].endTimeSeconds <
                    noisyGapTimeline[1].startTimeSeconds &&
                std::isfinite(noisyGapTimeline[0].confidence) &&
                std::isfinite(noisyGapTimeline[1].confidence);
            noisySilentGapValid = noisySilentGapValid && remainsSeparated;
        }
        check(noisySilentGapValid,
              "low-level noise in a silent gap does not create phantom bass events or merge repeated notes");

        // Quiet noise before and after an isolated bass phrase must not be
        // transcribed as extra notes, and the detected event should stay close
        // to the true phrase boundaries despite overlapping windows.
        MonoAnalysisBuffer edgeNoiseBass;
        edgeNoiseBass.sampleRate = sampleRate;
        const std::size_t edgeSilenceSamples = bassWindowSamples * 2;
        const std::size_t edgeNoteSamples = bassWindowSamples * 4;
        edgeNoiseBass.samples.resize(edgeSilenceSamples * 2 + edgeNoteSamples);
        std::uint32_t edgeNoiseState = 0x13579BDFu;
        for (std::size_t i = 0; i < edgeNoiseBass.samples.size(); ++i) {
            edgeNoiseState = edgeNoiseState * 1664525u + 1013904223u;
            const double noise =
                (static_cast<double>((edgeNoiseState >> 8) & 0xFFFFu) /
                     32767.5 - 1.0) * 0.0015;
            edgeNoiseBass.samples[i] = static_cast<float>(noise);
        }
        for (std::size_t i = 0; i < edgeNoteSamples; ++i) {
            const double time = static_cast<double>(i) / sampleRate;
            edgeNoiseBass.samples[edgeSilenceSamples + i] +=
                static_cast<float>(0.65 * std::sin(
                    2.0 * 3.141592653589793 * repeatedBassFrequency * time));
        }

        bool edgeNoiseTimelineValid = true;
        for (const auto hopSize : separatedHopSizes) {
            std::vector<BassNoteEvent> edgeTimeline;
            const bool transcribed = transcribeBassNotes(
                edgeNoiseBass, bassWindowSamples, hopSize, edgeTimeline,
                bassError);
            const double actualStart =
                static_cast<double>(edgeSilenceSamples) / sampleRate;
            const double actualEnd =
                static_cast<double>(edgeSilenceSamples + edgeNoteSamples) /
                sampleRate;
            const bool onePhraseOnly = transcribed &&
                edgeTimeline.size() == 1 &&
                edgeTimeline.front().midiNote == 40 &&
                edgeTimeline.front().startTimeSeconds >=
                    actualStart - static_cast<double>(bassWindowSamples) /
                                      sampleRate &&
                edgeTimeline.front().startTimeSeconds <= actualStart &&
                edgeTimeline.front().endTimeSeconds >= actualEnd &&
                edgeTimeline.front().endTimeSeconds <=
                    actualEnd + static_cast<double>(bassWindowSamples) /
                                   sampleRate;
            edgeNoiseTimelineValid = edgeNoiseTimelineValid && onePhraseOnly;
        }
        check(edgeNoiseTimelineValid,
              "low-level noise at clip edges does not create phantom bass notes or significantly extend an isolated note");

        // Noise-only clips at several low amplitudes must not be promoted to
        // bass notes. A failed transcription must also leave caller data intact.
        const std::array<float, 3> noiseOnlyAmplitudes = {{
            0.0005f, 0.0015f, 0.003f
        }};
        bool noiseOnlyRejected = true;
        for (std::size_t amplitudeIndex = 0;
             amplitudeIndex < noiseOnlyAmplitudes.size(); ++amplitudeIndex) {
            MonoAnalysisBuffer noiseOnlyBass;
            noiseOnlyBass.sampleRate = sampleRate;
            noiseOnlyBass.samples.resize(bassWindowSamples * 8);
            std::uint32_t noiseOnlyState =
                0xA5A50001u + static_cast<std::uint32_t>(amplitudeIndex);
            for (auto& sample : noiseOnlyBass.samples) {
                noiseOnlyState = noiseOnlyState * 1664525u + 1013904223u;
                const double unitNoise =
                    static_cast<double>((noiseOnlyState >> 8) & 0xFFFFu) /
                        32767.5 - 1.0;
                sample = static_cast<float>(
                    unitNoise * noiseOnlyAmplitudes[amplitudeIndex]);
            }

            for (const auto hopSize : separatedHopSizes) {
                std::vector<BassNoteEvent> preservedDestination = {{
                    0.25, 0.5, 40, 0.75f, 2
                }};
                const bool transcribed = transcribeBassNotes(
                    noiseOnlyBass, bassWindowSamples, hopSize,
                    preservedDestination, bassError);
                const bool rejectedWithoutMutation = !transcribed &&
                    preservedDestination.size() == 1 &&
                    preservedDestination.front().startTimeSeconds == 0.25 &&
                    preservedDestination.front().endTimeSeconds == 0.5 &&
                    preservedDestination.front().midiNote == 40 &&
                    preservedDestination.front().confidence == 0.75f &&
                    preservedDestination.front().analyzedWindowCount == 2;
                noiseOnlyRejected = noiseOnlyRejected &&
                                    rejectedWithoutMutation;
            }
        }
        check(noiseOnlyRejected,
              "noise-only bass clips at multiple low amplitudes are rejected without modifying existing destination events");

        // Confidence and analyzed-window accounting should remain valid as
        // the same phrase is evaluated with progressively denser hop sizes.
        std::array<float, 3> passingNoteConfidences = {};
        std::array<std::size_t, 3> analyzedWindowTotals = {};
        for (std::size_t hopIndex = 0;
             hopIndex < shortTransitionHopSizes.size(); ++hopIndex) {
            const auto hopSize = shortTransitionHopSizes[hopIndex];
            std::vector<BassNoteEvent> confidenceTimeline;
            const bool transcribed = transcribeBassNotes(
                shortTransitionBass, bassWindowSamples, hopSize,
                confidenceTimeline, bassError);
            bool validConfidence = transcribed && !confidenceTimeline.empty();
            std::size_t analyzedWindowTotal = 0;
            float passingConfidence = -1.0f;
            for (const auto& event : confidenceTimeline) {
                validConfidence = validConfidence &&
                    std::isfinite(event.confidence) &&
                    event.confidence >= 0.0f && event.confidence <= 1.0f &&
                    event.analyzedWindowCount > 0;
                analyzedWindowTotal += event.analyzedWindowCount;
                if (event.midiNote == 43)
                    passingConfidence = event.confidence;
            }
            const std::size_t expectedWindowCount =
                1 + (shortTransitionBass.samples.size() - bassWindowSamples) /
                    hopSize;
            validConfidence = validConfidence &&
                analyzedWindowTotal == expectedWindowCount &&
                passingConfidence >= 0.0f;
            passingNoteConfidences[hopIndex] = passingConfidence;
            analyzedWindowTotals[hopIndex] = analyzedWindowTotal;
            check(validConfidence,
                  "bass event confidence stays finite and analyzed-window counts account for every analyzed hop");
        }
        const auto confidenceBounds = std::minmax_element(
            passingNoteConfidences.begin(), passingNoteConfidences.end());
        check(*confidenceBounds.second - *confidenceBounds.first <= 0.25f,
              "passing-note confidence remains reasonably stable across hop sizes");
        check(analyzedWindowTotals[0] > analyzedWindowTotals[1] &&
              analyzedWindowTotals[1] > analyzedWindowTotals[2],
              "smaller bass-analysis hops account for more analyzed windows");

        // A merged event's confidence must equal the arithmetic mean of
        // the individual analysis-window confidences that contributed to it.
        MonoAnalysisBuffer confidenceBass;
        confidenceBass.sampleRate = sampleRate;
        confidenceBass.samples.resize(bassWindowSamples * 3);
        const double confidenceFundamental = 440.0 *
            std::pow(2.0, (40 - 69) / 12.0);
        for (std::size_t segment = 0; segment < 3; ++segment) {
            for (std::size_t i = 0; i < bassWindowSamples; ++i) {
                const double time = static_cast<double>(i) / sampleRate;
                const double fundamental = 0.55 * std::sin(
                    2.0 * 3.141592653589793 * confidenceFundamental * time);
                const double upperHarmonic = segment == 1
                    ? 0.16 * std::sin(2.0 * 3.141592653589793 *
                                      confidenceFundamental * 2.0 * time)
                    : 0.0;
                confidenceBass.samples[segment * bassWindowSamples + i] =
                    static_cast<float>(fundamental + upperHarmonic);
            }
        }
        double expectedMergedConfidence = 0.0;
        bool individualConfidenceValid = true;
        for (std::size_t segment = 0; segment < 3; ++segment) {
            MonoAnalysisBuffer individualWindow;
            individualWindow.sampleRate = sampleRate;
            const auto begin = confidenceBass.samples.begin() +
                static_cast<std::ptrdiff_t>(segment * bassWindowSamples);
            individualWindow.samples.assign(begin, begin +
                static_cast<std::ptrdiff_t>(bassWindowSamples));
            BassPitchEstimate individualEstimate;
            const bool estimated = estimateBassPitch(
                individualWindow, individualEstimate, bassError);
            individualConfidenceValid = individualConfidenceValid &&
                estimated && individualEstimate.midiNote == 40 &&
                std::isfinite(individualEstimate.confidence) &&
                individualEstimate.confidence >= 0.0f &&
                individualEstimate.confidence <= 1.0f;
            if (estimated)
                expectedMergedConfidence += individualEstimate.confidence / 3.0;
        }
        std::vector<BassNoteEvent> mergedConfidenceTimeline;
        const bool mergedConfidenceValid = transcribeBassNotes(
            confidenceBass, bassWindowSamples, bassWindowSamples,
            mergedConfidenceTimeline, bassError) &&
            mergedConfidenceTimeline.size() == 1 &&
            mergedConfidenceTimeline.front().midiNote == 40 &&
            mergedConfidenceTimeline.front().analyzedWindowCount == 3 &&
            std::abs(mergedConfidenceTimeline.front().confidence -
                     expectedMergedConfidence) < 1.0e-5;
        check(individualConfidenceValid && mergedConfidenceValid,
              "merged bass-event confidence equals the mean of its contributing window confidences");

        // Confidence averaging must remain local to each contiguous note event:
        // a later return to the same pitch must start a fresh confidence average.
        const std::array<int, 5> confidencePhraseNotes = {{40, 40, 43, 43, 40}};
        MonoAnalysisBuffer segmentedConfidenceBass;
        segmentedConfidenceBass.sampleRate = sampleRate;
        segmentedConfidenceBass.samples.resize(bassWindowSamples *
                                                 confidencePhraseNotes.size());
        std::array<float, 5> expectedSegmentConfidences = {};
        bool segmentedEstimatesValid = true;
        for (std::size_t segment = 0;
             segment < confidencePhraseNotes.size(); ++segment) {
            const double frequency = 440.0 * std::pow(
                2.0, (confidencePhraseNotes[segment] - 69) / 12.0);
            MonoAnalysisBuffer individualWindow;
            individualWindow.sampleRate = sampleRate;
            individualWindow.samples.resize(bassWindowSamples);
            for (std::size_t i = 0; i < bassWindowSamples; ++i) {
                const double time = static_cast<double>(i) / sampleRate;
                const double fundamental = 0.55 * std::sin(
                    2.0 * 3.141592653589793 * frequency * time);
                const double harmonic = segment == 1 || segment == 3
                    ? 0.16 * std::sin(2.0 * 3.141592653589793 *
                                      frequency * 2.0 * time)
                    : 0.0;
                const float sample = static_cast<float>(fundamental + harmonic);
                segmentedConfidenceBass.samples[
                    segment * bassWindowSamples + i] = sample;
                individualWindow.samples[i] = sample;
            }
            BassPitchEstimate estimate;
            const bool estimated = estimateBassPitch(
                individualWindow, estimate, bassError);
            segmentedEstimatesValid = segmentedEstimatesValid && estimated &&
                estimate.midiNote == confidencePhraseNotes[segment] &&
                std::isfinite(estimate.confidence) &&
                estimate.confidence >= 0.0f && estimate.confidence <= 1.0f;
            if (estimated)
                expectedSegmentConfidences[segment] = estimate.confidence;
        }

        std::vector<BassNoteEvent> segmentedConfidenceTimeline;
        const bool segmentedTranscriptionValid = transcribeBassNotes(
            segmentedConfidenceBass, bassWindowSamples, bassWindowSamples,
            segmentedConfidenceTimeline, bassError) &&
            segmentedConfidenceTimeline.size() == 3 &&
            segmentedConfidenceTimeline[0].midiNote == 40 &&
            segmentedConfidenceTimeline[1].midiNote == 43 &&
            segmentedConfidenceTimeline[2].midiNote == 40 &&
            segmentedConfidenceTimeline[0].analyzedWindowCount == 2 &&
            segmentedConfidenceTimeline[1].analyzedWindowCount == 2 &&
            segmentedConfidenceTimeline[2].analyzedWindowCount == 1;
        const bool segmentedConfidenceAveragesMatch =
            segmentedTranscriptionValid &&
            std::abs(segmentedConfidenceTimeline[0].confidence -
                     (expectedSegmentConfidences[0] +
                      expectedSegmentConfidences[1]) * 0.5f) < 1.0e-5f &&
            std::abs(segmentedConfidenceTimeline[1].confidence -
                     (expectedSegmentConfidences[2] +
                      expectedSegmentConfidences[3]) * 0.5f) < 1.0e-5f &&
            std::abs(segmentedConfidenceTimeline[2].confidence -
                     expectedSegmentConfidences[4]) < 1.0e-5f;
        check(segmentedEstimatesValid && segmentedConfidenceAveragesMatch,
              "bass-event confidence averages reset at note transitions and remain isolated for a repeated pitch");

        // A long sustained note must retain one event, count every contributing
        // window, and keep its confidence equal to the mean of those windows.
        constexpr std::size_t sustainedWindowCount = 16;
        MonoAnalysisBuffer sustainedConfidenceBass;
        sustainedConfidenceBass.sampleRate = sampleRate;
        sustainedConfidenceBass.samples.resize(
            bassWindowSamples * sustainedWindowCount);
        const double sustainedFrequency = 440.0 *
            std::pow(2.0, (40 - 69) / 12.0);
        double expectedSustainedConfidence = 0.0;
        bool sustainedWindowEstimatesValid = true;
        for (std::size_t segment = 0;
             segment < sustainedWindowCount; ++segment) {
            MonoAnalysisBuffer individualWindow;
            individualWindow.sampleRate = sampleRate;
            individualWindow.samples.resize(bassWindowSamples);
            for (std::size_t i = 0; i < bassWindowSamples; ++i) {
                const std::size_t absoluteSample =
                    segment * bassWindowSamples + i;
                const double time = static_cast<double>(absoluteSample) /
                                    sampleRate;
                const double fundamental = 0.55 * std::sin(
                    2.0 * 3.141592653589793 * sustainedFrequency * time);
                const double harmonic = segment % 4 == 1
                    ? 0.14 * std::sin(2.0 * 3.141592653589793 *
                                      sustainedFrequency * 2.0 * time)
                    : 0.0;
                const float sample = static_cast<float>(fundamental + harmonic);
                sustainedConfidenceBass.samples[absoluteSample] = sample;
                individualWindow.samples[i] = sample;
            }
            BassPitchEstimate estimate;
            const bool estimated = estimateBassPitch(
                individualWindow, estimate, bassError);
            sustainedWindowEstimatesValid =
                sustainedWindowEstimatesValid && estimated &&
                estimate.midiNote == 40 &&
                std::isfinite(estimate.confidence) &&
                estimate.confidence >= 0.0f && estimate.confidence <= 1.0f;
            if (estimated)
                expectedSustainedConfidence +=
                    estimate.confidence / static_cast<double>(sustainedWindowCount);
        }

        std::vector<BassNoteEvent> sustainedConfidenceTimeline;
        const bool sustainedTranscriptionValid = transcribeBassNotes(
            sustainedConfidenceBass, bassWindowSamples, bassWindowSamples,
            sustainedConfidenceTimeline, bassError) &&
            sustainedConfidenceTimeline.size() == 1 &&
            sustainedConfidenceTimeline.front().midiNote == 40 &&
            sustainedConfidenceTimeline.front().analyzedWindowCount ==
                sustainedWindowCount &&
            std::isfinite(sustainedConfidenceTimeline.front().confidence) &&
            sustainedConfidenceTimeline.front().confidence >= 0.0f &&
            sustainedConfidenceTimeline.front().confidence <= 1.0f &&
            std::abs(sustainedConfidenceTimeline.front().confidence -
                     expectedSustainedConfidence) < 1.0e-5;
        check(sustainedWindowEstimatesValid && sustainedTranscriptionValid,
              "long sustained bass events preserve all contributing windows and their mean confidence");

        // Long sustained notes must keep event and confidence accounting stable
        // when overlapping analysis windows use progressively smaller hop sizes.
        const std::array<std::size_t, 3> sustainedHopSizes = {{
            bassWindowSamples / 4,
            bassWindowSamples / 3,
            bassWindowSamples / 2
        }};
        for (const auto hopSize : sustainedHopSizes) {
            const std::size_t expectedWindowCount =
                1 + (sustainedConfidenceBass.samples.size() - bassWindowSamples) /
                    hopSize;
            double expectedHopConfidence = 0.0;
            bool individualHopEstimatesValid = true;
            for (std::size_t windowIndex = 0;
                 windowIndex < expectedWindowCount; ++windowIndex) {
                MonoAnalysisBuffer individualWindow;
                individualWindow.sampleRate = sampleRate;
                const auto begin = sustainedConfidenceBass.samples.begin() +
                    static_cast<std::ptrdiff_t>(windowIndex * hopSize);
                individualWindow.samples.assign(
                    begin, begin + static_cast<std::ptrdiff_t>(bassWindowSamples));
                BassPitchEstimate estimate;
                const bool estimated = estimateBassPitch(
                    individualWindow, estimate, bassError);
                individualHopEstimatesValid =
                    individualHopEstimatesValid && estimated &&
                    estimate.midiNote == 40 &&
                    std::isfinite(estimate.confidence) &&
                    estimate.confidence >= 0.0f && estimate.confidence <= 1.0f;
                if (estimated)
                    expectedHopConfidence += estimate.confidence /
                        static_cast<double>(expectedWindowCount);
            }

            std::vector<BassNoteEvent> hopTimeline;
            const bool transcribed = transcribeBassNotes(
                sustainedConfidenceBass, bassWindowSamples, hopSize,
                hopTimeline, bassError);
            const bool validHopTimeline = transcribed &&
                hopTimeline.size() == 1 &&
                hopTimeline.front().midiNote == 40 &&
                hopTimeline.front().analyzedWindowCount == expectedWindowCount &&
                std::isfinite(hopTimeline.front().confidence) &&
                hopTimeline.front().confidence >= 0.0f &&
                hopTimeline.front().confidence <= 1.0f &&
                std::abs(hopTimeline.front().confidence -
                         expectedHopConfidence) < 1.0e-5;
            check(individualHopEstimatesValid && validHopTimeline,
                  "long sustained bass event count and mean confidence remain exact across overlapping hop sizes");
        }

        // A sustained bass note with a changing amplitude envelope must remain
        // one event, while confidence still averages the individual windows.
        const std::array<float, 8> sustainedAmplitudes = {{
            0.38f, 0.62f, 0.47f, 0.71f, 0.43f, 0.66f, 0.52f, 0.74f
        }};
        MonoAnalysisBuffer amplitudeVariedBass;
        amplitudeVariedBass.sampleRate = sampleRate;
        amplitudeVariedBass.samples.resize(
            bassWindowSamples * sustainedAmplitudes.size());
        double expectedAmplitudeVariedConfidence = 0.0;
        bool amplitudeWindowEstimatesValid = true;
        for (std::size_t segment = 0;
             segment < sustainedAmplitudes.size(); ++segment) {
            MonoAnalysisBuffer individualWindow;
            individualWindow.sampleRate = sampleRate;
            individualWindow.samples.resize(bassWindowSamples);
            for (std::size_t i = 0; i < bassWindowSamples; ++i) {
                const std::size_t absoluteSample =
                    segment * bassWindowSamples + i;
                const double time = static_cast<double>(absoluteSample) /
                                    sampleRate;
                const float sample = static_cast<float>(
                    sustainedAmplitudes[segment] *
                    std::sin(2.0 * 3.141592653589793 *
                             sustainedFrequency * time));
                amplitudeVariedBass.samples[absoluteSample] = sample;
                individualWindow.samples[i] = sample;
            }
            BassPitchEstimate estimate;
            const bool estimated = estimateBassPitch(
                individualWindow, estimate, bassError);
            amplitudeWindowEstimatesValid =
                amplitudeWindowEstimatesValid && estimated &&
                estimate.midiNote == 40 &&
                std::isfinite(estimate.confidence) &&
                estimate.confidence >= 0.0f && estimate.confidence <= 1.0f;
            if (estimated)
                expectedAmplitudeVariedConfidence += estimate.confidence /
                    static_cast<double>(sustainedAmplitudes.size());
        }

        std::vector<BassNoteEvent> amplitudeVariedTimeline;
        const bool amplitudeVariedTimelineValid = transcribeBassNotes(
            amplitudeVariedBass, bassWindowSamples, bassWindowSamples,
            amplitudeVariedTimeline, bassError) &&
            amplitudeVariedTimeline.size() == 1 &&
            amplitudeVariedTimeline.front().midiNote == 40 &&
            amplitudeVariedTimeline.front().analyzedWindowCount ==
                sustainedAmplitudes.size() &&
            std::isfinite(amplitudeVariedTimeline.front().confidence) &&
            amplitudeVariedTimeline.front().confidence >= 0.0f &&
            amplitudeVariedTimeline.front().confidence <= 1.0f &&
            std::abs(amplitudeVariedTimeline.front().confidence -
                     expectedAmplitudeVariedConfidence) < 1.0e-5;
        check(amplitudeWindowEstimatesValid && amplitudeVariedTimelineValid,
              "sustained bass events remain merged and average confidence correctly across changing amplitudes");

        // The same amplitude-envelope variation must remain stable when
        // analysis windows overlap at different hop sizes.
        const std::array<std::size_t, 3> amplitudeVariedHopSizes = {{
            bassWindowSamples / 4,
            bassWindowSamples / 3,
            bassWindowSamples / 2
        }};
        for (const auto hopSize : amplitudeVariedHopSizes) {
            const std::size_t expectedWindowCount =
                1 + (amplitudeVariedBass.samples.size() - bassWindowSamples) /
                    hopSize;
            double expectedOverlappedConfidence = 0.0;
            bool overlappedWindowEstimatesValid = true;
            for (std::size_t windowIndex = 0;
                 windowIndex < expectedWindowCount; ++windowIndex) {
                MonoAnalysisBuffer individualWindow;
                individualWindow.sampleRate = sampleRate;
                const auto begin = amplitudeVariedBass.samples.begin() +
                    static_cast<std::ptrdiff_t>(windowIndex * hopSize);
                individualWindow.samples.assign(
                    begin, begin + static_cast<std::ptrdiff_t>(bassWindowSamples));
                BassPitchEstimate estimate;
                const bool estimated = estimateBassPitch(
                    individualWindow, estimate, bassError);
                overlappedWindowEstimatesValid =
                    overlappedWindowEstimatesValid && estimated &&
                    estimate.midiNote == 40 &&
                    std::isfinite(estimate.confidence) &&
                    estimate.confidence >= 0.0f && estimate.confidence <= 1.0f;
                if (estimated)
                    expectedOverlappedConfidence += estimate.confidence /
                        static_cast<double>(expectedWindowCount);
            }

            std::vector<BassNoteEvent> overlappedAmplitudeTimeline;
            const bool overlappedAmplitudeValid = transcribeBassNotes(
                amplitudeVariedBass, bassWindowSamples, hopSize,
                overlappedAmplitudeTimeline, bassError) &&
                overlappedAmplitudeTimeline.size() == 1 &&
                overlappedAmplitudeTimeline.front().midiNote == 40 &&
                overlappedAmplitudeTimeline.front().analyzedWindowCount ==
                    expectedWindowCount &&
                std::isfinite(overlappedAmplitudeTimeline.front().confidence) &&
                overlappedAmplitudeTimeline.front().confidence >= 0.0f &&
                overlappedAmplitudeTimeline.front().confidence <= 1.0f &&
                std::abs(overlappedAmplitudeTimeline.front().confidence -
                         expectedOverlappedConfidence) < 1.0e-5;
            check(overlappedWindowEstimatesValid && overlappedAmplitudeValid,
                  "amplitude-varied sustained bass confidence and window accounting remain exact across overlapping hop sizes");
        }

        // A gradual gain ramp across one sustained bass note must not split
        // the note or destabilize confidence accounting.
        MonoAnalysisBuffer rampedAmplitudeBass;
        rampedAmplitudeBass.sampleRate = sampleRate;
        rampedAmplitudeBass.samples.resize(bassWindowSamples * 8);
        for (std::size_t i = 0; i < rampedAmplitudeBass.samples.size(); ++i) {
            const double progress =
                static_cast<double>(i) /
                static_cast<double>(rampedAmplitudeBass.samples.size() - 1);
            const double amplitude = 0.24 + 0.56 * progress;
            const double time = static_cast<double>(i) / sampleRate;
            rampedAmplitudeBass.samples[i] = static_cast<float>(
                amplitude * std::sin(2.0 * 3.141592653589793 *
                                     sustainedFrequency * time));
        }

        bool rampedAmplitudeValid = true;
        const std::array<std::size_t, 3> rampedHopSizes = {{
            bassWindowSamples / 4,
            bassWindowSamples / 3,
            bassWindowSamples / 2
        }};
        for (const auto hopSize : rampedHopSizes) {
            const std::size_t expectedWindowCount =
                1 + (rampedAmplitudeBass.samples.size() - bassWindowSamples) /
                    hopSize;
            double expectedConfidence = 0.0;
            bool windowEstimatesValid = true;
            for (std::size_t windowIndex = 0;
                 windowIndex < expectedWindowCount; ++windowIndex) {
                MonoAnalysisBuffer window;
                window.sampleRate = sampleRate;
                const auto begin = rampedAmplitudeBass.samples.begin() +
                    static_cast<std::ptrdiff_t>(windowIndex * hopSize);
                window.samples.assign(
                    begin, begin + static_cast<std::ptrdiff_t>(bassWindowSamples));
                BassPitchEstimate estimate;
                const bool estimated = estimateBassPitch(window, estimate, bassError);
                windowEstimatesValid = windowEstimatesValid && estimated &&
                    estimate.midiNote == 40 &&
                    std::isfinite(estimate.confidence) &&
                    estimate.confidence >= 0.0f && estimate.confidence <= 1.0f;
                if (estimated)
                    expectedConfidence += estimate.confidence /
                        static_cast<double>(expectedWindowCount);
            }

            std::vector<BassNoteEvent> rampedTimeline;
            const bool timelineValid = transcribeBassNotes(
                rampedAmplitudeBass, bassWindowSamples, hopSize,
                rampedTimeline, bassError) &&
                rampedTimeline.size() == 1 &&
                rampedTimeline.front().midiNote == 40 &&
                rampedTimeline.front().analyzedWindowCount == expectedWindowCount &&
                std::isfinite(rampedTimeline.front().confidence) &&
                rampedTimeline.front().confidence >= 0.0f &&
                rampedTimeline.front().confidence <= 1.0f &&
                std::abs(rampedTimeline.front().confidence - expectedConfidence) <
                    1.0e-5;
            rampedAmplitudeValid =
                rampedAmplitudeValid && windowEstimatesValid && timelineValid;
        }
        check(rampedAmplitudeValid,
              "gradually changing bass amplitude remains one event with exact confidence averaging across hop sizes");

        // A gentle noise floor must not fragment a sustained bass note
        // while its amplitude ramps gradually.
        MonoAnalysisBuffer rampedNoisyBass;
        rampedNoisyBass.sampleRate = sampleRate;
        rampedNoisyBass.samples.resize(bassWindowSamples * 8);
        std::uint32_t noiseState = 0x13579BDFu;
        for (std::size_t i = 0; i < rampedNoisyBass.samples.size(); ++i) {
            const double progress =
                static_cast<double>(i) /
                static_cast<double>(rampedNoisyBass.samples.size() - 1);
            const double amplitude = 0.24 + 0.56 * progress;
            const double time = static_cast<double>(i) / sampleRate;
            noiseState = noiseState * 1664525u + 1013904223u;
            const double noise =
                (static_cast<double>((noiseState >> 8) & 0xFFFFu) / 32767.5 -
                 1.0) * 0.003;
            const double bass = amplitude *
                std::sin(2.0 * 3.141592653589793 * sustainedFrequency * time);
            rampedNoisyBass.samples[i] = static_cast<float>(bass + noise);
        }

        bool rampedNoisyBassValid = true;
        const std::array<std::size_t, 3> noisyRampHopSizes = {{
            bassWindowSamples / 4,
            bassWindowSamples / 3,
            bassWindowSamples / 2
        }};
        for (const auto hopSize : noisyRampHopSizes) {
            const std::size_t expectedWindowCount =
                1 + (rampedNoisyBass.samples.size() - bassWindowSamples) /
                    hopSize;
            double expectedConfidence = 0.0;
            bool individualEstimatesValid = true;
            for (std::size_t windowIndex = 0;
                 windowIndex < expectedWindowCount; ++windowIndex) {
                MonoAnalysisBuffer window;
                window.sampleRate = sampleRate;
                const auto begin = rampedNoisyBass.samples.begin() +
                    static_cast<std::ptrdiff_t>(windowIndex * hopSize);
                window.samples.assign(
                    begin, begin + static_cast<std::ptrdiff_t>(bassWindowSamples));
                BassPitchEstimate estimate;
                const bool estimated = estimateBassPitch(window, estimate, bassError);
                individualEstimatesValid = individualEstimatesValid && estimated &&
                    estimate.midiNote == 40 &&
                    std::isfinite(estimate.confidence) &&
                    estimate.confidence >= 0.0f && estimate.confidence <= 1.0f;
                if (estimated)
                    expectedConfidence += estimate.confidence /
                        static_cast<double>(expectedWindowCount);
            }

            std::vector<BassNoteEvent> noisyRampTimeline;
            const bool timelineValid = transcribeBassNotes(
                rampedNoisyBass, bassWindowSamples, hopSize,
                noisyRampTimeline, bassError) &&
                noisyRampTimeline.size() == 1 &&
                noisyRampTimeline.front().midiNote == 40 &&
                noisyRampTimeline.front().analyzedWindowCount == expectedWindowCount &&
                std::isfinite(noisyRampTimeline.front().confidence) &&
                noisyRampTimeline.front().confidence >= 0.0f &&
                noisyRampTimeline.front().confidence <= 1.0f &&
                std::abs(noisyRampTimeline.front().confidence - expectedConfidence) <
                    1.0e-5;
            rampedNoisyBassValid =
                rampedNoisyBassValid && individualEstimatesValid && timelineValid;
        }
        check(rampedNoisyBassValid,
              "low-level noise does not fragment a gradually ramped sustained bass note across hop sizes");

        // A brief amplitude dip should not split a sustained bass note.
        MonoAnalysisBuffer dippedBass;
        dippedBass.sampleRate = sampleRate;
        dippedBass.samples.resize(bassWindowSamples * 8);
        const std::size_t dipStart = dippedBass.samples.size() / 2;
        const std::size_t dipLength = static_cast<std::size_t>(sampleRate * 0.04);
        for (std::size_t i = 0; i < dippedBass.samples.size(); ++i) {
            const double time = static_cast<double>(i) / sampleRate;
            const bool insideDip = i >= dipStart && i < dipStart + dipLength;
            const double amplitude = insideDip ? 0.035 : 0.58;
            dippedBass.samples[i] = static_cast<float>(
                amplitude * std::sin(
                    2.0 * 3.141592653589793 * sustainedFrequency * time));
        }

        bool briefDipValid = true;
        const std::array<std::size_t, 3> briefDipHopSizes = {{
            bassWindowSamples / 4,
            bassWindowSamples / 3,
            bassWindowSamples / 2
        }};
        for (const auto hopSize : briefDipHopSizes) {
            const std::size_t expectedWindowCount =
                1 + (dippedBass.samples.size() - bassWindowSamples) / hopSize;
            std::vector<BassNoteEvent> dipTimeline;
            const bool timelineValid = transcribeBassNotes(
                dippedBass, bassWindowSamples, hopSize, dipTimeline, bassError) &&
                dipTimeline.size() == 1 &&
                dipTimeline.front().midiNote == 40 &&
                dipTimeline.front().analyzedWindowCount == expectedWindowCount &&
                std::isfinite(dipTimeline.front().confidence) &&
                dipTimeline.front().confidence >= 0.0f &&
                dipTimeline.front().confidence <= 1.0f;
            briefDipValid = briefDipValid && timelineValid;
        }
        check(briefDipValid,
              "a brief amplitude dip does not split a sustained bass note across hop sizes");

        // Sweep brief gain dips across the note timeline and several durations.
        // This guards against position-dependent gaps being mistaken for note ends.
        bool dipSweepValid = true;
        const std::array<double, 3> dipPositions = {{0.20, 0.50, 0.80}};
        const std::array<double, 3> dipDurationsSeconds = {{0.02, 0.04, 0.06}};
        for (const double position : dipPositions) {
            for (const double durationSeconds : dipDurationsSeconds) {
                MonoAnalysisBuffer sweptDipBass;
                sweptDipBass.sampleRate = sampleRate;
                sweptDipBass.samples.resize(bassWindowSamples * 8);
                const std::size_t dipBegin = static_cast<std::size_t>(
                    static_cast<double>(sweptDipBass.samples.size()) * position);
                const std::size_t dipSamples = static_cast<std::size_t>(
                    sampleRate * durationSeconds);
                for (std::size_t i = 0; i < sweptDipBass.samples.size(); ++i) {
                    const double time = static_cast<double>(i) / sampleRate;
                    const bool insideDip =
                        i >= dipBegin && i < dipBegin + dipSamples;
                    const double amplitude = insideDip ? 0.035 : 0.58;
                    sweptDipBass.samples[i] = static_cast<float>(
                        amplitude * std::sin(
                            2.0 * 3.141592653589793 * sustainedFrequency * time));
                }

                for (const auto hopSize : briefDipHopSizes) {
                    const std::size_t expectedWindowCount =
                        1 + (sweptDipBass.samples.size() - bassWindowSamples) /
                            hopSize;
                    std::vector<BassNoteEvent> sweptTimeline;
                    const bool timelineValid = transcribeBassNotes(
                        sweptDipBass, bassWindowSamples, hopSize,
                        sweptTimeline, bassError) &&
                        sweptTimeline.size() == 1 &&
                        sweptTimeline.front().midiNote == 40 &&
                        sweptTimeline.front().analyzedWindowCount ==
                            expectedWindowCount &&
                        std::isfinite(sweptTimeline.front().confidence) &&
                        sweptTimeline.front().confidence >= 0.0f &&
                        sweptTimeline.front().confidence <= 1.0f;
                    dipSweepValid = dipSweepValid && timelineValid;
                }
            }
        }
        check(dipSweepValid,
              "sustained bass remains one event for short amplitude dips at different positions and durations");

        // Multiple separated short dips must not fragment one sustained bass note.
        MonoAnalysisBuffer repeatedDipBass;
        repeatedDipBass.sampleRate = sampleRate;
        repeatedDipBass.samples.resize(bassWindowSamples * 8);
        const std::array<double, 3> repeatedDipPositions = {{0.18, 0.47, 0.76}};
        const std::array<double, 3> repeatedDipDurations = {{0.025, 0.045, 0.03}};
        for (std::size_t i = 0; i < repeatedDipBass.samples.size(); ++i) {
            const double time = static_cast<double>(i) / sampleRate;
            bool insideDip = false;
            for (std::size_t dipIndex = 0;
                 dipIndex < repeatedDipPositions.size(); ++dipIndex) {
                const std::size_t dipBegin = static_cast<std::size_t>(
                    static_cast<double>(repeatedDipBass.samples.size()) *
                    repeatedDipPositions[dipIndex]);
                const std::size_t dipLength = static_cast<std::size_t>(
                    sampleRate * repeatedDipDurations[dipIndex]);
                insideDip = insideDip ||
                    (i >= dipBegin && i < dipBegin + dipLength);
            }
            const double amplitude = insideDip ? 0.035 : 0.58;
            repeatedDipBass.samples[i] = static_cast<float>(
                amplitude * std::sin(
                    2.0 * 3.141592653589793 * sustainedFrequency * time));
        }

        bool repeatedDipsValid = true;
        for (const auto hopSize : briefDipHopSizes) {
            const std::size_t expectedWindowCount =
                1 + (repeatedDipBass.samples.size() - bassWindowSamples) /
                    hopSize;
            std::vector<BassNoteEvent> repeatedDipTimeline;
            const bool timelineValid = transcribeBassNotes(
                repeatedDipBass, bassWindowSamples, hopSize,
                repeatedDipTimeline, bassError) &&
                repeatedDipTimeline.size() == 1 &&
                repeatedDipTimeline.front().midiNote == 40 &&
                repeatedDipTimeline.front().analyzedWindowCount ==
                    expectedWindowCount &&
                std::isfinite(repeatedDipTimeline.front().confidence) &&
                repeatedDipTimeline.front().confidence >= 0.0f &&
                repeatedDipTimeline.front().confidence <= 1.0f;
            repeatedDipsValid = repeatedDipsValid && timelineValid;
        }
        check(repeatedDipsValid,
              "multiple separated short amplitude dips do not fragment one sustained bass note across hop sizes");

        // Combine repeated short gain dips with low-level deterministic noise.
        // This checks that both real-world imperfections together still produce
        // one stable sustained bass event at every supported hop size.
        MonoAnalysisBuffer noisyRepeatedDipBass;
        noisyRepeatedDipBass.sampleRate = sampleRate;
        noisyRepeatedDipBass.samples.resize(bassWindowSamples * 8);
        std::uint32_t repeatedDipNoiseState = 0x6D2B79F5u;
        for (std::size_t i = 0; i < noisyRepeatedDipBass.samples.size(); ++i) {
            const double time = static_cast<double>(i) / sampleRate;
            bool insideDip = false;
            for (std::size_t dipIndex = 0;
                 dipIndex < repeatedDipPositions.size(); ++dipIndex) {
                const std::size_t dipBegin = static_cast<std::size_t>(
                    static_cast<double>(noisyRepeatedDipBass.samples.size()) *
                    repeatedDipPositions[dipIndex]);
                const std::size_t dipLength = static_cast<std::size_t>(
                    sampleRate * repeatedDipDurations[dipIndex]);
                insideDip = insideDip ||
                    (i >= dipBegin && i < dipBegin + dipLength);
            }
            repeatedDipNoiseState =
                repeatedDipNoiseState * 1664525u + 1013904223u;
            const double noise =
                (static_cast<double>((repeatedDipNoiseState >> 8) & 0xFFFFu) /
                 32767.5 - 1.0) * 0.002;
            const double amplitude = insideDip ? 0.035 : 0.58;
            const double bass = amplitude *
                std::sin(2.0 * 3.141592653589793 * sustainedFrequency * time);
            noisyRepeatedDipBass.samples[i] =
                static_cast<float>(bass + noise);
        }

        bool noisyRepeatedDipsValid = true;
        for (const auto hopSize : briefDipHopSizes) {
            const std::size_t expectedWindowCount =
                1 + (noisyRepeatedDipBass.samples.size() - bassWindowSamples) /
                    hopSize;
            std::vector<BassNoteEvent> noisyRepeatedDipTimeline;
            const bool timelineValid = transcribeBassNotes(
                noisyRepeatedDipBass, bassWindowSamples, hopSize,
                noisyRepeatedDipTimeline, bassError) &&
                noisyRepeatedDipTimeline.size() == 1 &&
                noisyRepeatedDipTimeline.front().midiNote == 40 &&
                noisyRepeatedDipTimeline.front().analyzedWindowCount ==
                    expectedWindowCount &&
                std::isfinite(noisyRepeatedDipTimeline.front().confidence) &&
                noisyRepeatedDipTimeline.front().confidence >= 0.0f &&
                noisyRepeatedDipTimeline.front().confidence <= 1.0f;
            noisyRepeatedDipsValid =
                noisyRepeatedDipsValid && timelineValid;
        }
        check(noisyRepeatedDipsValid,
              "multiple short amplitude dips with low-level noise preserve one sustained bass event across hop sizes");

        // Vary the depth of each short dip, from near-silence to a shallow
        // attenuation, to ensure event continuity is not tied to one gain level.
        const std::array<double, 3> variedDipAmplitudes = {{
            0.005, 0.025, 0.12
        }};
        MonoAnalysisBuffer variedDepthDipBass;
        variedDepthDipBass.sampleRate = sampleRate;
        variedDepthDipBass.samples.resize(bassWindowSamples * 8);
        for (std::size_t i = 0; i < variedDepthDipBass.samples.size(); ++i) {
            const double time = static_cast<double>(i) / sampleRate;
            double amplitude = 0.58;
            for (std::size_t dipIndex = 0;
                 dipIndex < repeatedDipPositions.size(); ++dipIndex) {
                const std::size_t dipBegin = static_cast<std::size_t>(
                    static_cast<double>(variedDepthDipBass.samples.size()) *
                    repeatedDipPositions[dipIndex]);
                const std::size_t dipLength = static_cast<std::size_t>(
                    sampleRate * repeatedDipDurations[dipIndex]);
                if (i >= dipBegin && i < dipBegin + dipLength)
                    amplitude = variedDipAmplitudes[dipIndex];
            }
            variedDepthDipBass.samples[i] = static_cast<float>(
                amplitude * std::sin(
                    2.0 * 3.141592653589793 * sustainedFrequency * time));
        }

        bool variedDipDepthsValid = true;
        for (const auto hopSize : briefDipHopSizes) {
            const std::size_t expectedWindowCount =
                1 + (variedDepthDipBass.samples.size() - bassWindowSamples) /
                    hopSize;
            std::vector<BassNoteEvent> variedDipTimeline;
            const bool timelineValid = transcribeBassNotes(
                variedDepthDipBass, bassWindowSamples, hopSize,
                variedDipTimeline, bassError) &&
                variedDipTimeline.size() == 1 &&
                variedDipTimeline.front().midiNote == 40 &&
                variedDipTimeline.front().analyzedWindowCount ==
                    expectedWindowCount &&
                std::isfinite(variedDipTimeline.front().confidence) &&
                variedDipTimeline.front().confidence >= 0.0f &&
                variedDipTimeline.front().confidence <= 1.0f;
            variedDipDepthsValid =
                variedDipDepthsValid && timelineValid;
        }
        check(variedDipDepthsValid,
              "sustained bass remains one event across repeated dips with varied attenuation depths");



        // Combine different attenuation depths with deterministic low-level noise.
        // Each dip has a distinct gain while the underlying MIDI 40 note remains sustained.
        MonoAnalysisBuffer noisyVariedDepthDipBass;
        noisyVariedDepthDipBass.sampleRate = sampleRate;
        noisyVariedDepthDipBass.samples.resize(bassWindowSamples * 8);
        std::uint32_t variedDipNoiseState = 0xA341316Cu;
        for (std::size_t i = 0; i < noisyVariedDepthDipBass.samples.size(); ++i) {
            const double time = static_cast<double>(i) / sampleRate;
            double amplitude = 0.58;
            for (std::size_t dipIndex = 0;
                 dipIndex < repeatedDipPositions.size(); ++dipIndex) {
                const std::size_t dipBegin = static_cast<std::size_t>(
                    static_cast<double>(noisyVariedDepthDipBass.samples.size()) *
                    repeatedDipPositions[dipIndex]);
                const std::size_t dipLength = static_cast<std::size_t>(
                    sampleRate * repeatedDipDurations[dipIndex]);
                if (i >= dipBegin && i < dipBegin + dipLength)
                    amplitude = variedDipAmplitudes[dipIndex];
            }
            variedDipNoiseState =
                variedDipNoiseState * 1664525u + 1013904223u;
            const double noise =
                (static_cast<double>((variedDipNoiseState >> 8) & 0xFFFFu) /
                 32767.5 - 1.0) * 0.002;
            const double bass = amplitude *
                std::sin(2.0 * 3.141592653589793 * sustainedFrequency * time);
            noisyVariedDepthDipBass.samples[i] =
                static_cast<float>(bass + noise);
        }

        bool noisyVariedDipDepthsValid = true;
        for (const auto hopSize : briefDipHopSizes) {
            const std::size_t expectedWindowCount =
                1 + (noisyVariedDepthDipBass.samples.size() - bassWindowSamples) /
                    hopSize;
            std::vector<BassNoteEvent> noisyVariedDipTimeline;
            const bool timelineValid = transcribeBassNotes(
                noisyVariedDepthDipBass, bassWindowSamples, hopSize,
                noisyVariedDipTimeline, bassError) &&
                noisyVariedDipTimeline.size() == 1 &&
                noisyVariedDipTimeline.front().midiNote == 40 &&
                noisyVariedDipTimeline.front().analyzedWindowCount ==
                    expectedWindowCount &&
                std::isfinite(noisyVariedDipTimeline.front().confidence) &&
                noisyVariedDipTimeline.front().confidence >= 0.0f &&
                noisyVariedDipTimeline.front().confidence <= 1.0f;
            noisyVariedDipDepthsValid =
                noisyVariedDipDepthsValid && timelineValid;
        }
        check(noisyVariedDipDepthsValid,
              "sustained bass remains one event across noisy repeated dips with varied attenuation depths");

        // Model short gain dips with gradual fade-in/fade-out edges rather than
        // abrupt steps, while retaining varied depths and deterministic noise.
        MonoAnalysisBuffer fadedDipBass;
        fadedDipBass.sampleRate = sampleRate;
        fadedDipBass.samples.resize(bassWindowSamples * 8);
        std::uint32_t fadedDipNoiseState = 0xC8013EA4u;
        for (std::size_t i = 0; i < fadedDipBass.samples.size(); ++i) {
            const double time = static_cast<double>(i) / sampleRate;
            double gain = 0.58;
            for (std::size_t dipIndex = 0;
                 dipIndex < repeatedDipPositions.size(); ++dipIndex) {
                const std::size_t dipBegin = static_cast<std::size_t>(
                    static_cast<double>(fadedDipBass.samples.size()) *
                    repeatedDipPositions[dipIndex]);
                const std::size_t dipLength = static_cast<std::size_t>(
                    sampleRate * repeatedDipDurations[dipIndex]);
                const std::size_t fadeSamples = std::max<std::size_t>(
                    1, static_cast<std::size_t>(sampleRate * 0.008));
                const std::size_t dipEnd = dipBegin + dipLength;
                if (i >= dipBegin && i < dipEnd) {
                    const std::size_t fadeIn = i - dipBegin;
                    const std::size_t fadeOut = dipEnd - 1 - i;
                    const double edge = std::min(
                        1.0, static_cast<double>(std::min(fadeIn, fadeOut) + 1) /
                                 static_cast<double>(fadeSamples));
                    const double dipGain = variedDipAmplitudes[dipIndex];
                    gain = 0.58 + (dipGain - 0.58) * edge;
                }
            }
            fadedDipNoiseState =
                fadedDipNoiseState * 1664525u + 1013904223u;
            const double noise =
                (static_cast<double>((fadedDipNoiseState >> 8) & 0xFFFFu) /
                 32767.5 - 1.0) * 0.002;
            const double bass = gain *
                std::sin(2.0 * 3.141592653589793 * sustainedFrequency * time);
            fadedDipBass.samples[i] = static_cast<float>(bass + noise);
        }

        bool fadedDipTimelineValid = true;
        for (const auto hopSize : briefDipHopSizes) {
            const std::size_t expectedWindowCount =
                1 + (fadedDipBass.samples.size() - bassWindowSamples) /
                    hopSize;
            std::vector<BassNoteEvent> fadedDipTimeline;
            const bool timelineValid = transcribeBassNotes(
                fadedDipBass, bassWindowSamples, hopSize,
                fadedDipTimeline, bassError) &&
                fadedDipTimeline.size() == 1 &&
                fadedDipTimeline.front().midiNote == 40 &&
                fadedDipTimeline.front().analyzedWindowCount ==
                    expectedWindowCount &&
                std::isfinite(fadedDipTimeline.front().confidence) &&
                fadedDipTimeline.front().confidence >= 0.0f &&
                fadedDipTimeline.front().confidence <= 1.0f;
            fadedDipTimelineValid =
                fadedDipTimelineValid && timelineValid;
        }
        check(fadedDipTimelineValid,
              "sustained bass remains one event across noisy varied dips with gradual gain transitions");

        // Isolated broadband clicks in silence must not become sustained bass notes.
        // Move the transient through the buffer and vary its polarity/amplitude so
        // event detection cannot depend on one convenient impulse placement.
        MonoAnalysisBuffer transientOnlyBass;
        transientOnlyBass.sampleRate = sampleRate;
        transientOnlyBass.samples.assign(bassWindowSamples * 8, 0.0f);
        const std::array<double, 3> transientPositions = {{0.20, 0.50, 0.80}};
        const std::array<float, 3> transientAmplitudes = {{0.35f, -0.75f, 0.55f}};
        for (std::size_t transientIndex = 0;
             transientIndex < transientPositions.size(); ++transientIndex) {
            const auto transientSample = static_cast<std::size_t>(
                static_cast<double>(transientOnlyBass.samples.size()) *
                transientPositions[transientIndex]);
            transientOnlyBass.samples[transientSample] =
                transientAmplitudes[transientIndex];
        }

        bool transientOnlyRejected = true;
        for (const auto hopSize : briefDipHopSizes) {
            std::vector<BassNoteEvent> transientTimeline;
            const bool timelineValid = !transcribeBassNotes(
                transientOnlyBass, bassWindowSamples, hopSize,
                transientTimeline, bassError) && transientTimeline.empty();
            transientOnlyRejected = transientOnlyRejected && timelineValid;
        }
        check(transientOnlyRejected,
              "isolated broadband clicks in silence do not create sustained bass timeline events across hop sizes");

        // Invalid sample rates must be rejected before timestamp calculation,
        // and a failed call must leave the caller's previous timeline intact.
        MonoAnalysisBuffer invalidRateBass = bassSequence;
        invalidRateBass.sampleRate = 0.0;
        std::vector<BassNoteEvent> preservedBassTimeline = {{
            1.0, 2.0, 45, 0.75f, 2
        }};
        check(!transcribeBassNotes(invalidRateBass, bassWindowSamples,
                                   bassWindowSamples, preservedBassTimeline, bassError) &&
              preservedBassTimeline.size() == 1 &&
              preservedBassTimeline.front().midiNote == 45 &&
              preservedBassTimeline.front().startTimeSeconds == 1.0,
              "bass transcription rejects an invalid sample rate without modifying the destination");

        MonoAnalysisBuffer nonFiniteBass = bassSequence;
        nonFiniteBass.samples[bassWindowSamples] =
            std::numeric_limits<float>::quiet_NaN();
        check(!transcribeBassNotes(nonFiniteBass, bassWindowSamples,
                                   bassWindowSamples, preservedBassTimeline, bassError) &&
              preservedBassTimeline.size() == 1 &&
              preservedBassTimeline.front().midiNote == 45,
              "bass transcription rejects non-finite samples transactionally");
    }

    if (failures != 0) {
        std::cerr << failures << " project model test(s) failed.\n";
        return 1;
    }

    std::cout << "Core project model and JSON persistence checks passed.\n";
    return 0;
}
