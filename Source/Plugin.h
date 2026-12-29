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
    bool loadInstrumentSample(int track, const juce::File& file, int rootNote, std::string& error) {
        if (track < 0 || track >= trackCount) { error = "Invalid instrument track."; return false; }
        const bool loaded = sampleEngines[static_cast<size_t>(track)].loadSample(file, rootNote, error);
        if (loaded) { samplePaths[static_cast<size_t>(track)] = file.getFullPathName(); sampleRoots[static_cast<size_t>(track)] = rootNote; }
        return loaded;
    }
    void clearInstrumentSample(int track) noexcept {
        if (track >= 0 && track < trackCount) { sampleEngines[static_cast<size_t>(track)].clearSample(); samplePaths[static_cast<size_t>(track)].clear(); }
    }
    bool hasInstrumentSample(int track) const noexcept {
        return track >= 0 && track < trackCount && sampleEngines[static_cast<size_t>(track)].hasSample();
    }
    bool hasAnyInstrumentSample() const noexcept {
        for (const auto& engine : sampleEngines) if (engine.hasSample()) return true;
        return false;
    }
    void setPlaying(bool);
    bool isPlaying() const { return playing.load(); }
    void setBpm(float v) { bpm.store(juce::jlimit(50.0f,200.0f,v)); }
    float getBpm() const { return bpm.load(); }
    int getPlayhead() const { return playhead.load(); }
    juce::AudioProcessorValueTreeState params;
private:
    juce::Synthesiser synth;
    std::array<kubilay::audio::RealtimeSampleEngine, trackCount> sampleEngines;
    std::array<juce::String, trackCount> samplePaths{};
    std::array<int, trackCount> sampleRoots{{60,60,60,60}};
    std::array<std::array<std::atomic<bool>,stepCount>,trackCount> pattern;
    std::atomic<float> bpm{100.0f};
    std::atomic<bool> playing{false};
    std::atomic<int> playhead{0};
    double samplesUntilStep=0.0, currentSampleRate=44100.0;
    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR(StudioProcessor)
};
