#pragma once
#include <juce_audio_utils/juce_audio_utils.h>
#include <array>
#include <atomic>
#include <string>
#include "Audio/RealtimeSampleEngine.h"

class StudioProcessor : public juce::AudioProcessor
{
public:
    static constexpr int trackCount=4, stepCount=16;
    enum Track { Melody, Drums, Bass, Sub808 };
    StudioProcessor();
    void prepareToPlay(double,int) override;
    void releaseResources() override;
    void reset() override;
    bool isBusesLayoutSupported(const BusesLayout& l) const override { return l.getMainOutputChannelSet()==juce::AudioChannelSet::stereo(); }
    void processBlock(juce::AudioBuffer<float>&,juce::MidiBuffer&) override;
    juce::AudioProcessorEditor* createEditor() override;
    bool hasEditor() const override { return true; }
    const juce::String getName() const override { return JucePlugin_Name; }
    bool acceptsMidi() const override { return true; }
    bool producesMidi() const override { return false; }
    double getTailLengthSeconds() const override { return 3.0; }
    int getNumPrograms() override { return 1; }
    int getCurrentProgram() override { return 0; }
    void setCurrentProgram(int) override {}
    const juce::String getProgramName(int) override { return "Default"; }
    void changeProgramName(int,const juce::String&) override {}
    void getStateInformation(juce::MemoryBlock&) override;
    void setStateInformation(const void*,int) override;
    void toggleStep(int,int);
    bool isStepOn(int,int) const;
    void generatePattern();
    struct SampleZoneAssignment { juce::String path; int low = 0; int high = 127; int root = 60; };
    bool loadInstrumentSample(int track, const juce::File& file, int rootNote, std::string& error) {
        if (track < 0 || track >= trackCount) { error = "Invalid instrument track."; return false; }
        const bool loaded = sampleEngines[static_cast<size_t>(track)].loadSample(file, rootNote, error);
        if (loaded) { sampleZones[static_cast<size_t>(track)].clear(); sampleZones[static_cast<size_t>(track)].push_back({file.getFullPathName(),0,127,rootNote}); }
        return loaded;
    }
    bool addInstrumentSampleZone(int track, const juce::File& file, int low, int high, int root, std::string& error) {
        if (track < 0 || track >= trackCount) { error = "Invalid instrument track."; return false; }
        if (!sampleEngines[static_cast<size_t>(track)].addSampleZone(file,low,high,root,error)) return false;
        sampleZones[static_cast<size_t>(track)].push_back({file.getFullPathName(),low,high,root});
        return true;
    }
    void clearInstrumentSample(int track) noexcept {
        if (track >= 0 && track < trackCount) { sampleEngines[static_cast<size_t>(track)].clearSample(); sampleZones[static_cast<size_t>(track)].clear(); }
    }
    bool hasInstrumentSample(int track) const noexcept {
        return track >= 0 && track < trackCount && sampleEngines[static_cast<size_t>(track)].hasSample();
    }
    int getInstrumentZoneCount(int track) const noexcept {
        return track >= 0 && track < trackCount ? sampleEngines[static_cast<size_t>(track)].getZoneCount() : 0;
    }
    bool hasAnyInstrumentSample() const noexcept {
        for (const auto& engine : sampleEngines) if (engine.hasSample()) return true;
        return false;
    }
    void setPlaying(bool);
    bool isPlaying() const { return playing.load(); }
    bool isTrackMuted(int track) const noexcept { return track >= 0 && track < trackCount && trackMuteParams[(size_t)track]->load() > 0.5f; }
    bool isTrackSolo(int track) const noexcept { return track >= 0 && track < trackCount && trackSoloParams[(size_t)track]->load() > 0.5f; }
    void setBpm(float v) { bpm.store(juce::jlimit(50.0f,200.0f,v)); }
    float getBpm() const { return bpm.load(); }
    int getPlayhead() const { return playhead.load(); }
    juce::AudioProcessorValueTreeState params;
private:
    std::array<juce::Synthesiser, trackCount> synths;
    std::array<juce::AudioBuffer<float>, trackCount> laneBuffers;
    juce::MidiBuffer sequencerRenderMidi;
    static constexpr int sequencerMidiCapacityBytes = 65536;
    std::array<kubilay::audio::RealtimeSampleEngine, trackCount> sampleEngines;
    std::array<std::vector<SampleZoneAssignment>, trackCount> sampleZones{};
    std::array<std::atomic<float>*,trackCount> trackVolumeParams{},trackPanParams{},trackMuteParams{},trackSoloParams{};
    std::atomic<float>* masterGainParam=nullptr;
    std::array<std::array<std::atomic<bool>,stepCount>,trackCount> pattern;
    std::atomic<float> bpm{100.0f};
    std::atomic<bool> playing{false};
    std::atomic<int> playhead{0};
    double samplesUntilStep=0.0, currentSampleRate=44100.0;
    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR(StudioProcessor)
};
