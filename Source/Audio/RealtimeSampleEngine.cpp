#include "RealtimeSampleEngine.h"

#include <algorithm>
#include <cmath>
#include <limits>

namespace kubilay::audio {

bool RealtimeSampleEngine::loadSample(const juce::File& file, int rootNote, std::string& error)
{
    clearSample();
    return addSampleZone(file, 0, 127, rootNote, error);
}

int RealtimeSampleEngine::getZoneCount() const noexcept
{
    const auto* zones = activeZones.load(std::memory_order_acquire);
    return zones != nullptr ? zones->count : 0;
}

bool RealtimeSampleEngine::addSampleZone(const juce::File& file, int lowNote, int highNote,
                                         int rootNote, std::string& error)
{
    error.clear();
    if (rootNote < 0 || rootNote > 127 || lowNote < 0 || highNote > 127 || lowNote > highNote || rootNote < lowNote || rootNote > highNote) {
        error = "Zone notes must be 0-127, low <= high, and root must be inside the zone.";
        return false;
    }
    if (!file.existsAsFile()) {
        error = "Sample file does not exist.";
        return false;
    }

    juce::AudioFormatManager formats;
    formats.registerBasicFormats();
    std::unique_ptr<juce::AudioFormatReader> reader(formats.createReaderFor(file));
    if (reader == nullptr) {
        error = "Sample format is not supported.";
        return false;
    }
    if (!std::isfinite(reader->sampleRate) || reader->sampleRate < 8000.0 ||
        reader->sampleRate > 384000.0 || reader->lengthInSamples == 0 ||
        reader->lengthInSamples > static_cast<juce::int64>(reader->sampleRate * 600.0) ||
        reader->lengthInSamples > std::numeric_limits<int>::max() || reader->numChannels == 0) {
        error = "Sample metadata is outside supported limits.";
        return false;
    }

    const int channels = static_cast<int>(juce::jmin(2u, reader->numChannels));
    const int frames = static_cast<int>(reader->lengthInSamples);
    const auto decodedBytes = static_cast<std::uint64_t>(frames) *
                              static_cast<std::uint64_t>(channels) * sizeof(float);
    if (decodedBytes > maximumSampleBytes || retainedBytes > maximumRetainedBytes - decodedBytes) {
        error = "Sample memory limit reached. Clear the plugin instance and load smaller samples.";
        return false;
    }

    auto decoded = std::make_unique<SampleData>();
    decoded->audio.setSize(channels, frames, false, true, false);
    if (!reader->read(&decoded->audio, 0, frames, 0, true, channels > 1)) {
        error = "Sample audio data could not be decoded.";
        return false;
    }
    decoded->sampleRate = reader->sampleRate;
    decoded->rootNote = rootNote;

    const auto* published = decoded.get();
    const auto* current = activeZones.load(std::memory_order_acquire);
    if (current != nullptr && current->count >= maximumZones) {
        error = "Instrument zone limit reached (16 zones).";
        return false;
    }
    auto nextZones = std::make_unique<ZoneSet>();
    if (current != nullptr) *nextZones = *current;
    nextZones->zones[static_cast<size_t>(nextZones->count++)] = Zone{published, lowNote, highNote};
    const auto* publishedZones = nextZones.get();
    retainedSamples.push_back(std::move(decoded));
    retainedZoneSets.push_back(std::move(nextZones));
    retainedBytes += decodedBytes;
    activeZones.store(publishedZones, std::memory_order_release);
    requestReset();
    return true;
}

void RealtimeSampleEngine::clearSample() noexcept
{
    activeZones.store(nullptr, std::memory_order_release);
    requestReset();
}

void RealtimeSampleEngine::prepare(double sampleRate) noexcept
{
    if (std::isfinite(sampleRate) && sampleRate >= 8000.0 && sampleRate <= 384000.0)
        outputSampleRate = sampleRate;
    reset();
}

void RealtimeSampleEngine::reset() noexcept
{
    for (auto& voice : voices)
        voice = Voice{};
}

void RealtimeSampleEngine::startVoice(int note, float velocity) noexcept
{
    const auto* zones = activeZones.load(std::memory_order_acquire);
    if (zones == nullptr || note < 0 || note > 127)
        return;
    const SampleData* sample = nullptr;
    int bestDistance = std::numeric_limits<int>::max();
    for (int i = 0; i < zones->count; ++i) {
        const auto& zone = zones->zones[static_cast<size_t>(i)];
        if (note >= zone.lowNote && note <= zone.highNote) {
            const int distance = std::abs(note - zone.sample->rootNote);
            if (distance < bestDistance) { bestDistance = distance; sample = zone.sample; }
        }
    }
    if (sample == nullptr)
        return;

    Voice* selected = nullptr;
    for (auto& voice : voices) {
        if (!voice.active) { selected = &voice; break; }
    }
    if (selected == nullptr) {
        selected = &*std::min_element(voices.begin(), voices.end(),
            [](const Voice& a, const Voice& b) { return a.age < b.age; });
    }

    const double pitch = std::pow(2.0, (note - sample->rootNote) / 12.0);
    *selected = Voice{};
    selected->sample = sample;
    selected->note = note;
    selected->velocity = juce::jlimit(0.0f, 1.0f, velocity);
    selected->increment = sample->sampleRate * pitch / outputSampleRate;
    selected->age = ++voiceAge;
    selected->active = true;
}

void RealtimeSampleEngine::stopVoice(int note) noexcept
{
    constexpr int releaseLength = 2400; // 50 ms at 48 kHz, scaled below.
    for (auto& voice : voices) {
        if (voice.active && voice.note == note && voice.releaseSamples < 0) {
            voice.releaseSamples = juce::jmax(1, static_cast<int>(std::round(outputSampleRate * (releaseLength / 48000.0))));
            voice.releaseStep = 1.0f / static_cast<float>(voice.releaseSamples);
        }
    }
}

void RealtimeSampleEngine::handleMidi(const juce::MidiMessage& message) noexcept
{
    if (message.isNoteOn())
        startVoice(message.getNoteNumber(), message.getFloatVelocity());
    else if (message.isNoteOff())
        stopVoice(message.getNoteNumber());
    else if (message.isAllNotesOff() || message.isAllSoundOff())
        reset();
}

void RealtimeSampleEngine::processBlock(juce::AudioBuffer<float>& output,
                                        const juce::MidiBuffer& midi, int midiChannel, int numSamples) noexcept
{
    if (output.getNumChannels() == 0 || output.getNumSamples() == 0)
        return;
    if (resetRequested.exchange(false, std::memory_order_acq_rel))
        reset();

    juce::MidiBuffer::Iterator iterator(midi);
    juce::MidiMessage message;
    int eventPosition = 0;
    bool hasEvent = iterator.getNextEvent(message, eventPosition);

    const int framesToRender = numSamples < 0 ? output.getNumSamples()
                                               : juce::jlimit(0, output.getNumSamples(), numSamples);
    for (int frame = 0; frame < framesToRender; ++frame) {
        while (hasEvent && eventPosition <= frame) {
            if (midiChannel == 0 || message.getChannel() == midiChannel)
                handleMidi(message);
            hasEvent = iterator.getNextEvent(message, eventPosition);
        }

        float left = 0.0f;
        float right = 0.0f;
        for (auto& voice : voices) {
            if (!voice.active || voice.sample == nullptr)
                continue;

            const auto& audio = voice.sample->audio;
            const int sourceFrames = audio.getNumSamples();
            if (voice.position >= sourceFrames) {
                voice.active = false;
                continue;
            }

            const int index0 = juce::jlimit(0, sourceFrames - 1, static_cast<int>(voice.position));
            const int index1 = juce::jmin(index0 + 1, sourceFrames - 1);
            const float fraction = static_cast<float>(voice.position - index0);
            const int channels = audio.getNumChannels();
            float l = audio.getSample(0, index0) +
                      (audio.getSample(0, index1) - audio.getSample(0, index0)) * fraction;
            float r = channels > 1
                ? audio.getSample(1, index0) + (audio.getSample(1, index1) - audio.getSample(1, index0)) * fraction
                : l;

            float release = 1.0f;
            if (voice.releaseSamples >= 0) {
                release = voice.releaseGain;
                voice.releaseGain -= voice.releaseStep;
                --voice.releaseSamples;
                if (voice.releaseSamples <= 0 || voice.releaseGain <= 0.0f) {
                    voice.active = false;
                    continue;
                }
            }
            const float level = voice.velocity * release * 0.25f;
            left += l * level;
            right += r * level;
            voice.position += voice.increment;
        }

        if (output.getNumChannels() == 1)
            output.addSample(0, frame, (left + right) * 0.5f);
        else {
            output.addSample(0, frame, left);
            output.addSample(1, frame, right);
            for (int channel = 2; channel < output.getNumChannels(); ++channel)
                output.addSample(channel, frame, (left + right) * 0.5f);
        }
    }
}

} // namespace kubilay::audio
