#include "../Source/Plugin.h"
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
    auto* cutoff = p.params.getParameter ("cutoff");
    cutoff->setValueNotifyingHost (0.2f);
    juce::MemoryBlock state;
    p.getStateInformation (state);
    cutoff->setValueNotifyingHost (0.9f);
    p.setStateInformation (state.getData(), (int) state.getSize());
    check (std::abs (cutoff->getValue() - 0.2f) < 0.001f, "state restored");
    return failures;
}
