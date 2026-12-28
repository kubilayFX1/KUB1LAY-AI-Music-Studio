#include "Plugin.h"
using APVTS = juce::AudioProcessorValueTreeState;

namespace
{
struct Sound : juce::SynthesiserSound
{
    bool appliesToNote (int) override { return true; }
    bool appliesToChannel (int) override { return true; }
};

// Band-limited (PolyBLEP) saw -> one-pole low-pass -> ADSR.
struct Voice : juce::SynthesiserVoice
{
    explicit Voice (APVTS& s) : p (s) {}
    bool canPlaySound (juce::SynthesiserSound* s) override { return dynamic_cast<Sound*> (s) != nullptr; }
    void startNote (int note, float velocity, juce::SynthesiserSound*, int) override
    {
        step = juce::MidiMessage::getMidiNoteInHertz (note) / getSampleRate();
        level = velocity * 0.25f;
        phase = 0.0; low = 0.0f;
        env.setSampleRate (getSampleRate());
        env.setParameters ({ *p.getRawParameterValue ("attack"), 0.2f, 0.7f, *p.getRawParameterValue ("release") });
        env.noteOn();
    }
    void stopNote (float, bool tail) override
    {
        if (tail) { env.noteOff(); return; }
        env.reset(); clearCurrentNote();
    }
    void pitchWheelMoved (int) override {}
    void controllerMoved (int, int) override {}
    void renderNextBlock (juce::AudioBuffer<float>& out, int start, int num) override
    {
        if (! isVoiceActive()) return;
        const auto cutoff = juce::jmin (p.getRawParameterValue ("cutoff")->load(), (float) getSampleRate() * 0.45f);
        const auto k = 1.0f - std::exp (-juce::MathConstants<float>::twoPi * cutoff / (float) getSampleRate());
        for (int i = start; i < start + num; ++i)
        {
            auto saw = 2.0 * phase - 1.0;
            if (phase < step)             { auto t = phase / step;         saw -= t + t - t * t - 1.0; }
            else if (phase > 1.0 - step)  { auto t = (phase - 1.0) / step; saw -= t * t + t + t + 1.0; }
            if ((phase += step) >= 1.0) phase -= 1.0;
            low += k * ((float) saw - low);
            const auto v = low * level * env.getNextSample();
            for (int c = 0; c < out.getNumChannels(); ++c) out.addSample (c, i, v);
            if (! env.isActive()) { clearCurrentNote(); break; }
        }
    }
    APVTS& p;
    juce::ADSR env;
    double phase = 0.0, step = 0.0;
    float level = 0.0f, low = 0.0f;
};

APVTS::ParameterLayout layout()
{
    auto f = [] (const char* id, const char* name, float lo, float hi, float def)
    {
        juce::NormalisableRange<float> r (lo, hi);
        r.setSkewForCentre (std::sqrt (juce::jmax (lo, 0.001f) * hi));
        return std::make_unique<juce::AudioParameterFloat> (juce::ParameterID { id, 1 }, name, r, def);
    };
    return { f ("gain", "Gain", 0.001f, 1.0f, 0.7f), f ("cutoff", "Cutoff", 80.0f, 18000.0f, 4000.0f),
             f ("attack", "Attack", 0.001f, 2.0f, 0.01f), f ("release", "Release", 0.01f, 3.0f, 0.3f) };
}

struct Editor : juce::AudioProcessorEditor
{
    explicit Editor (StudioProcessor& p)
        : AudioProcessorEditor (p), keys (p.keyboard, juce::MidiKeyboardComponent::horizontalKeyboard)
    {
        const char* ids[]   = { "gain", "cutoff", "attack", "release" };
        const char* names[] = { "Ses", "Filtre", "Atak", "Sönüm" };
        for (int i = 0; i < 4; ++i)
        {
            knob[i].setSliderStyle (juce::Slider::RotaryHorizontalVerticalDrag);
            knob[i].setTextBoxStyle (juce::Slider::TextBoxBelow, false, 80, 20);
            knob[i].setColour (juce::Slider::rotarySliderFillColourId, juce::Colour (0xff9b5cff));
            label[i].setText (juce::String::fromUTF8 (names[i]), juce::dontSendNotification);
            label[i].setJustificationType (juce::Justification::centred);
            addAndMakeVisible (knob[i]); addAndMakeVisible (label[i]);
            link[i] = std::make_unique<APVTS::SliderAttachment> (p.params, ids[i], knob[i]);
        }
        addAndMakeVisible (keys);
        setSize (640, 320);
    }
    void paint (juce::Graphics& g) override
    {
        g.fillAll (juce::Colour (0xff0d1024));
        g.setColour (juce::Colours::white);
        g.setFont (22.0f);
        g.drawText ("KUB1LAY AI MUSIC STUDIO", getLocalBounds().removeFromTop (50), juce::Justification::centred);
    }
    void resized() override
    {
        auto area = getLocalBounds().withTrimmedTop (50);
        keys.setBounds (area.removeFromBottom (90));
        const int w = area.getWidth() / 4;
        for (int i = 0; i < 4; ++i)
        {
            auto cell = area.removeFromLeft (w).reduced (8);
            label[i].setBounds (cell.removeFromTop (20));
            knob[i].setBounds (cell);
        }
    }
    juce::Slider knob[4];
    juce::Label label[4];
    std::unique_ptr<APVTS::SliderAttachment> link[4];
    juce::MidiKeyboardComponent keys;
};
}

StudioProcessor::StudioProcessor()
    : AudioProcessor (BusesProperties().withOutput ("Output", juce::AudioChannelSet::stereo(), true)),
      params (*this, nullptr, "STATE", layout())
{
    synth.addSound (new Sound());
    for (int i = 0; i < 16; ++i) synth.addVoice (new Voice (params));
}
void StudioProcessor::prepareToPlay (double sr, int) { synth.setCurrentPlaybackSampleRate (sr); keyboard.reset(); }
void StudioProcessor::processBlock (juce::AudioBuffer<float>& buffer, juce::MidiBuffer& midi)
{
    juce::ScopedNoDenormals noDenormals;
    buffer.clear();
    keyboard.processNextMidiBuffer (midi, 0, buffer.getNumSamples(), true);
    synth.renderNextBlock (buffer, midi, 0, buffer.getNumSamples());
    buffer.applyGain (*params.getRawParameterValue ("gain"));
}
juce::AudioProcessorEditor* StudioProcessor::createEditor() { return new Editor (*this); }
void StudioProcessor::getStateInformation (juce::MemoryBlock& d)
{
    if (auto xml = params.copyState().createXml()) copyXmlToBinary (*xml, d);
}
void StudioProcessor::setStateInformation (const void* data, int size)
{
    if (auto xml = getXmlFromBinary (data, size))
        if (xml->hasTagName (params.state.getType())) params.replaceState (juce::ValueTree::fromXml (*xml));
}
juce::AudioProcessor* JUCE_CALLTYPE createPluginFilter() { return new StudioProcessor(); }
