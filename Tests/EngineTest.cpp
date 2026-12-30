#include "../Source/Plugin.h"
#include "../Source/Audio/RealtimeSampleEngine.h"
#include <iostream>

static int failures = 0;
static void check (bool ok, const char* what) { std::cout << (ok ? "PASS " : "FAIL ") << what << '\n'; failures += ! ok; }

int main()
{
    juce::ScopedJuceInitialiser_GUI init;
    StudioProcessor p;
    for (double sr : { 44100.0, 96000.0 })
    {
        p.prepareToPlay (sr, 512);
        juce::AudioBuffer<float> b (2, 512);
        juce::MidiBuffer m;
        p.processBlock (b, m);
        check (b.getMagnitude (0, 512) == 0.0f, "silent without notes");
        m.addEvent (juce::MidiMessage::noteOn (1, 69, 0.8f), 0);
        p.processBlock (b, m);
        check (b.getMagnitude (0, 0, 512) > 0.01f && b.getMagnitude (1, 0, 512) > 0.01f, "stereo sound on note-on");
        m.clear(); m.addEvent (juce::MidiMessage::noteOff (1, 69), 0);
        p.processBlock (b, m);
        m.clear();
        for (int i = 0; i < (int) (sr * 2 / 512); ++i) p.processBlock (b, m);
        check (b.getMagnitude (0, 512) == 0.0f, "no stuck note after note-off");
    }

    // A host may occasionally send a block larger than its advertised maximum.
    // Scratch buffers are prepared ahead of time and the active range must still render.
    StudioProcessor oversizedBlockProcessor;
    oversizedBlockProcessor.prepareToPlay(44100.0, 512);
    juce::AudioBuffer<float> oversizedAudio(2, 4096);
    juce::MidiBuffer oversizedMidi;
    oversizedMidi.addEvent(juce::MidiMessage::noteOn(1, 69, 0.9f), 0);
    oversizedBlockProcessor.processBlock(oversizedAudio, oversizedMidi);
    check(oversizedAudio.getMagnitude(0, 0, 4096) > 0.001f &&
          oversizedAudio.getMagnitude(1, 0, 4096) > 0.001f,
          "oversized host blocks still render every mixer lane");

    // Sequencer events are built in a preallocated scratch MIDI buffer and do
    // not mutate the MIDI buffer supplied by the host.
    StudioProcessor sequencerProcessor;
    sequencerProcessor.prepareToPlay(44100.0, 512);
    sequencerProcessor.generatePattern();
    sequencerProcessor.setPlaying(true);
    juce::AudioBuffer<float> sequencerAudio(2, 512);
    juce::MidiBuffer hostMidi;
    sequencerProcessor.processBlock(sequencerAudio, hostMidi);
    check(sequencerAudio.getMagnitude(0, 0, 512) > 0.001f &&
          hostMidi.getNumEvents() == 0,
          "sequencer renders from preallocated MIDI storage without modifying host MIDI");

    // Host MIDI must still be copied into the preallocated scratch buffer while
    // the internal sequencer adds its own events to the same render stream.
    StudioProcessor combinedMidiProcessor;
    combinedMidiProcessor.prepareToPlay(44100.0, 512);
    combinedMidiProcessor.generatePattern();
    combinedMidiProcessor.setPlaying(true);
    juce::AudioBuffer<float> combinedMidiAudio(2, 512);
    juce::MidiBuffer combinedHostMidi;
    combinedHostMidi.addEvent(juce::MidiMessage::noteOn(1, 72, 0.9f), 0);
    combinedMidiProcessor.processBlock(combinedMidiAudio, combinedHostMidi);
    check(combinedMidiAudio.getMagnitude(0, 0, 512) > 0.001f &&
          combinedMidiAudio.getMagnitude(1, 0, 512) > 0.001f &&
          combinedHostMidi.getNumEvents() == 1,
          "host MIDI and sequencer events render together without mutating host input");

    // Stress the reserved MIDI area at a low sample rate, maximum tempo, and
    // maximum pattern density across the full supported scratch-buffer range.
    StudioProcessor denseSequencerProcessor;
    denseSequencerProcessor.prepareToPlay(8000.0, 512);
    denseSequencerProcessor.setBpm(200.0f);
    for (int lane = 0; lane < StudioProcessor::trackCount; ++lane)
        for (int step = 0; step < StudioProcessor::stepCount; ++step)
            denseSequencerProcessor.toggleStep(lane, step);
    denseSequencerProcessor.setPlaying(true);
    juce::AudioBuffer<float> denseSequencerAudio(2, 65536);
    juce::MidiBuffer denseHostMidi;
    denseSequencerProcessor.processBlock(denseSequencerAudio, denseHostMidi);
    check(denseSequencerAudio.getMagnitude(0, 0, 65536) > 0.001f &&
          denseSequencerAudio.getMagnitude(1, 0, 65536) > 0.001f &&
          denseHostMidi.isEmpty(),
          "dense sequencer stays within reserved MIDI storage on a maximum-size block");

    // Real-time sampler: decode on the control thread, then render MIDI in fixed-size blocks.
    const auto fixtureFolder = juce::File::getSpecialLocation(juce::File::tempDirectory)
                                   .getChildFile("kub1lay_realtime_sampler_test");

    // Mixer routing: independent mute, solo, level and pan must affect real lane audio.
    auto setParam = [](StudioProcessor& processor, const juce::String& id, float value) {
        if (auto* parameter = processor.params.getParameter(id))
            parameter->setValueNotifyingHost(parameter->convertTo0to1(value));
    };
    auto renderNote = [](StudioProcessor& processor, int channel, int note) {
        processor.prepareToPlay(44100.0, 512);
        juce::AudioBuffer<float> audio(2, 512);
        juce::MidiBuffer events;
        events.addEvent(juce::MidiMessage::noteOn(channel, note, 0.9f), 0);
        processor.processBlock(audio, events);
        return audio;
    };
    StudioProcessor mixerBaseline;
    auto baselineAudio = renderNote(mixerBaseline, 1, 69);
    const float baselineLeft = baselineAudio.getMagnitude(0, 512);
    const float baselineRight = baselineAudio.getMagnitude(1, 512);
    check(baselineLeft > 0.001f && baselineRight > 0.001f,
          "mixer baseline produces audio on melody lane");

    StudioProcessor mutedMixer;
    setParam(mutedMixer, "mute0", 1.0f);
    auto mutedAudio = renderNote(mutedMixer, 1, 69);
    check(mutedAudio.getMagnitude(0, 512) < 0.000001f &&
          mutedAudio.getMagnitude(1, 512) < 0.000001f,
          "mute control silences its lane");

    StudioProcessor levelMixer;
    setParam(levelMixer, "volume0", 0.25f);
    auto quietAudio = renderNote(levelMixer, 1, 69);
    check(quietAudio.getMagnitude(0, 512) < baselineLeft * 0.36f &&
          quietAudio.getMagnitude(0, 512) > baselineLeft * 0.20f,
          "track volume control scales lane output");

    StudioProcessor panMixer;
    setParam(panMixer, "pan0", -1.0f);
    auto leftPannedAudio = renderNote(panMixer, 1, 69);
    check(leftPannedAudio.getMagnitude(0, 0, 512) > 0.001f &&
          leftPannedAudio.getMagnitude(1, 0, 512) < 0.000001f,
          "hard-left pan routes lane audio to left channel");

    StudioProcessor soloMixer;
    setParam(soloMixer, "solo1", 1.0f);
    juce::AudioBuffer<float> soloAudio(2, 512);
    juce::MidiBuffer soloMidi;
    soloMidi.addEvent(juce::MidiMessage::noteOn(1, 69, 0.9f), 0);
    soloMixer.prepareToPlay(44100.0, 512);
    soloMixer.processBlock(soloAudio, soloMidi);
    check(soloAudio.getMagnitude(0, 512) < 0.000001f &&
          soloAudio.getMagnitude(1, 512) < 0.000001f,
          "solo excludes non-solo lanes from the mix");

    fixtureFolder.deleteRecursively();
    fixtureFolder.createDirectory();
    const auto fixtureFile = fixtureFolder.getChildFile("sample.wav");
    {
        juce::WavAudioFormat wav;
        std::unique_ptr<juce::FileOutputStream> stream(fixtureFile.createOutputStream());
        if (stream) {
            std::unique_ptr<juce::AudioFormatWriter> writer(
                wav.createWriterFor(stream.release(), 8000.0, 1u, 16, juce::StringPairArray(), 0));
            if (writer) {
                juce::AudioBuffer<float> fixture(1, 1600);
                for (int i = 0; i < fixture.getNumSamples(); ++i)
                    fixture.setSample(0, i, 0.4f * std::sin(2.0 * juce::MathConstants<double>::pi * 220.0 * i / 8000.0));
                writer->writeFromAudioSampleBuffer(fixture, 0, fixture.getNumSamples());
            }
        }
    }
    kubilay::audio::RealtimeSampleEngine sampler;
    std::string samplerError;
    check(sampler.loadSample(fixtureFile, 57, samplerError), "real-time sampler decodes sample off the audio thread");
    sampler.prepare(8000.0);
    juce::AudioBuffer<float> boundedSampleBlock(2, 1024);
    boundedSampleBlock.clear();
    juce::MidiBuffer boundedSampleMidi;
    boundedSampleMidi.addEvent(juce::MidiMessage::noteOn(1, 57, 0.9f), 0);
    sampler.processBlock(boundedSampleBlock, boundedSampleMidi, 1, 512);
    check(boundedSampleBlock.getMagnitude(0, 0, 512) > 0.001f &&
          boundedSampleBlock.getMagnitude(0, 512, 512) == 0.0f,
          "sampler renders only the requested active scratch-buffer range");
    sampler.prepare(8000.0);
    juce::AudioBuffer<float> sampleBlock(2, 512);
    sampleBlock.clear();
    juce::MidiBuffer sampleMidi;
    sampleMidi.addEvent(juce::MidiMessage::noteOn(1, 57, 0.9f), 0);
    sampler.processBlock(sampleBlock, sampleMidi, 2);
    check(sampleBlock.getMagnitude(0, 512) == 0.0f,
          "sampler ignores MIDI events routed to another instrument lane");
    sampleBlock.clear();
    sampler.processBlock(sampleBlock, sampleMidi, 1);
    check(sampleBlock.getMagnitude(0, 512) > 0.01f &&
          sampleBlock.getMagnitude(1, 512) > 0.01f,
          "real-time sampler renders MIDI-triggered stereo audio on its assigned lane");
    sampleBlock.clear();
    sampleMidi.clear();
    sampleMidi.addEvent(juce::MidiMessage::noteOff(1, 57), 0);
    sampler.processBlock(sampleBlock, sampleMidi);
    check(sampleBlock.getMagnitude(0, 512) > 0.0f,
          "MIDI note-off starts a release tail");
    sampleBlock.clear();
    for (int i = 0; i < 8; ++i) {
        sampleBlock.clear();
        juce::MidiBuffer emptyMidi;
        sampler.processBlock(sampleBlock, emptyMidi);
    }
    check(sampleBlock.getMagnitude(0, 512) == 0.0f,
          "released sample voice does not remain stuck");
    sampleBlock.clear();
    sampleMidi.clear();
    sampleMidi.addEvent(juce::MidiMessage::noteOn(1, 57, 0.9f), 0);
    sampler.processBlock(sampleBlock, sampleMidi, 1);
    sampler.requestReset();
    sampleBlock.clear();
    juce::MidiBuffer resetMidi;
    sampler.processBlock(sampleBlock, resetMidi, 1);
    check(sampleBlock.getMagnitude(0, 512) == 0.0f,
          "audio thread safely consumes a pending stop/reset request");
    sampler.clearSample();
    check(!sampler.hasSample(), "active sample can be disabled");

    kubilay::audio::RealtimeSampleEngine zoneSampler;
    std::string zoneError;
    check(zoneSampler.addSampleZone(fixtureFile,48,59,57,zoneError),
          "first note-range sample zone loads");
    check(zoneSampler.addSampleZone(fixtureFile,60,72,69,zoneError),
          "second note-range sample zone loads");
    check(zoneSampler.getZoneCount()==2,"instrument stores two independent sample zones");
    zoneSampler.prepare(8000.0);
    juce::AudioBuffer<float> zoneBlock(2,512);
    zoneBlock.clear();
    juce::MidiBuffer zoneMidi;
    zoneMidi.addEvent(juce::MidiMessage::noteOn(1,69,0.8f),0);
    zoneSampler.processBlock(zoneBlock,zoneMidi,1);
    check(zoneBlock.getMagnitude(0,512)>0.01f,
          "MIDI note selects the matching sample zone");
    zoneBlock.clear();zoneMidi.clear();
    zoneMidi.addEvent(juce::MidiMessage::noteOn(1,80,0.8f),0);
    zoneSampler.requestReset();
    zoneSampler.processBlock(zoneBlock,zoneMidi,1);
    check(zoneBlock.getMagnitude(0,512)==0.0f,
          "notes outside all sample zones remain silent");

    StudioProcessor sourceProcessor;
    std::string processorLoadError;
    check(sourceProcessor.loadInstrumentSample(2, fixtureFile, 57, processorLoadError),
          "processor loads a sample into the selected independent lane");
    check(sourceProcessor.addInstrumentSampleZone(2,fixtureFile,60,72,69,processorLoadError),
          "processor adds a second sample zone to the same lane");
    juce::MemoryBlock processorState;
    sourceProcessor.getStateInformation(processorState);
    StudioProcessor restoredProcessor;
    restoredProcessor.setStateInformation(processorState.getData(), (int)processorState.getSize());
    check(restoredProcessor.hasInstrumentSample(2),
          "plugin state restores the assigned sample lane");
    check(restoredProcessor.getInstrumentZoneCount(2)==2,
          "plugin state restores every sample zone in the lane");
    sourceProcessor.prepareToPlay(8000.0,512);
    juce::AudioBuffer<float> mixedLaneBlock(2,512);
    juce::MidiBuffer mixedLaneMidi;
    mixedLaneMidi.addEvent(juce::MidiMessage::noteOn(1,60,0.8f),0);
    sourceProcessor.processBlock(mixedLaneBlock,mixedLaneMidi);
    check(mixedLaneBlock.getMagnitude(0,512)>0.001f,
          "unassigned instrument lanes keep their built-in synth while another lane uses samples");
    fixtureFolder.deleteRecursively();

    for(int lane=0;lane<4;++lane){
        const auto suffix=juce::String(lane);
        check(p.params.getParameter("attack"+suffix)!=nullptr,"lane has independent attack parameter");
        check(p.params.getParameter("decay"+suffix)!=nullptr,"lane has independent decay parameter");
        check(p.params.getParameter("sustain"+suffix)!=nullptr,"lane has independent sustain parameter");
        check(p.params.getParameter("release"+suffix)!=nullptr,"lane has independent release parameter");
    }
    auto* cutoff = p.params.getParameter ("cutoff");
    cutoff->setValueNotifyingHost (0.2f);
    juce::MemoryBlock state;
    p.getStateInformation (state);
    cutoff->setValueNotifyingHost (0.9f);
    p.setStateInformation (state.getData(), (int) state.getSize());
    check (std::abs (cutoff->getValue() - 0.2f) < 0.001f, "state restored");
    return failures;
}
