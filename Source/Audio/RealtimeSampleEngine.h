#pragma once

#include <juce_audio_formats/juce_audio_formats.h>
#include <array>
#include <cstdint>
#include <atomic>
#include <memory>
#include <string>
#include <vector>

namespace kubilay::audio {

// Polyphonic one-shot sample instrument. loadSample() decodes on the caller's
// thread; processBlock() performs no file I/O, heap allocation, or locking.
// Loaded buffers are retained until destruction so active voices never see freed data.
class RealtimeSampleEngine
{
public:
    static constexpr int maximumVoices = 32;
    static constexpr int maximumZones = 16;
    static constexpr std::uint64_t maximumSampleBytes = 256ull * 1024ull * 1024ull;
    static constexpr std::uint64_t maximumRetainedBytes = 512ull * 1024ull * 1024ull;

    RealtimeSampleEngine() = default;
    ~RealtimeSampleEngine() = default;

    RealtimeSampleEngine(const RealtimeSampleEngine&) = delete;
    RealtimeSampleEngine& operator=(const RealtimeSampleEngine&) = delete;

    bool loadSample(const juce::File& file, int rootNote, std::string& error);
    bool addSampleZone(const juce::File& file, int lowNote, int highNote, int rootNote, std::string& error);
    int getZoneCount() const noexcept;
    void clearSample() noexcept;
    bool hasSample() const noexcept { const auto* zones = activeZones.load(std::memory_order_acquire); return zones != nullptr && zones->count > 0; }
    void prepare(double sampleRate) noexcept;
    void reset() noexcept;
    void requestReset() noexcept { resetRequested.store(true, std::memory_order_release); }
    void processBlock(juce::AudioBuffer<float>& output, const juce::MidiBuffer& midi, int midiChannel = 0, int numSamples = -1) noexcept;

private:
    struct SampleData
    {
        juce::AudioBuffer<float> audio;
        double sampleRate = 44100.0;
        int rootNote = 60;
    };

    struct Zone
    {
        const SampleData* sample = nullptr;
        int lowNote = 0;
        int highNote = 127;
    };
    struct ZoneSet
    {
        std::array<Zone, maximumZones> zones{};
        int count = 0;
    };

    struct Voice
    {
        const SampleData* sample = nullptr;
        double position = 0.0;
        double increment = 1.0;
        float velocity = 0.0f;
        float releaseGain = 1.0f;
        int note = -1;
        int releaseSamples = -1;
        float releaseStep = 0.0f;
        std::uint64_t age = 0;
        bool active = false;
    };

    void handleMidi(const juce::MidiMessage& message) noexcept;
    void startVoice(int note, float velocity) noexcept;
    void stopVoice(int note) noexcept;

    std::atomic<const ZoneSet*> activeZones{nullptr};
    std::atomic<bool> resetRequested{false};
    // Written only by loadSample()/clearSample() on a non-audio thread.
    std::vector<std::unique_ptr<SampleData>> retainedSamples;
    std::vector<std::unique_ptr<ZoneSet>> retainedZoneSets;
    std::uint64_t retainedBytes = 0;
    std::array<Voice, maximumVoices> voices{};
    double outputSampleRate = 44100.0;
    std::uint64_t voiceAge = 0;
};

} // namespace kubilay::audio
