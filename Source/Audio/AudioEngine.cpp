#include "AudioEngine.h"

#include <algorithm>
#include <cmath>
#include <limits>

namespace kubilay::audio {
namespace {
constexpr double pi = 3.14159265358979323846;

float envelope(double t, double duration, double attack, double release)
{
    const double a = attack > 0.0 ? std::min(1.0, t / attack) : 1.0;
    const double remaining = duration - t;
    const double r = release > 0.0 ? std::min(1.0, remaining / release) : 1.0;
    return (float)std::max(0.0, std::min(a, r));
}

float instrumentSample(core::TrackType type, int note, double time, double duration,
                       double frequency, double sampleRate, double& phase)
{
    const double sr = 1.0; // phase is advanced by the caller using the actual sample rate.
    juce::ignoreUnused(sr);
    const double fade = envelope(time, duration, 0.008, type == core::TrackType::Drums ? 0.12 : 0.18);
    if (type == core::TrackType::Drums) {
        if (note == 36 || note == 35) {
            const double f = 48.0 + 105.0 * std::exp(-time * 28.0);
            phase += f / sampleRate;\n            if (phase >= 1.0) phase -= std::floor(phase);
            return (float)(std::sin(phase * 2.0 * pi) * std::exp(-time * 10.0) * 0.95);
        }
        if (note == 38 || note == 40) {
            const double noise = std::sin((time * 17371.0 + 0.31) * 91.7) *
                                 std::sin((time * 8191.0 + 0.73) * 37.1);
            return (float)(noise * std::exp(-time * 19.0) * 0.42);
        }
        const double noise = std::sin((time * 23011.0 + 0.17) * 131.3) *
                             std::sin((time * 11939.0 + 0.59) * 71.9);
        return (float)(noise * std::exp(-time * 65.0) * 0.22);
    }

    const double step = frequency * 0.000001; // replaced by sample-rate-aware phase increment below
    juce::ignoreUnused(step);
    const double fundamental = std::sin(phase * 2.0 * pi);
    if (type == core::TrackType::Bass)
        return (float)((fundamental * 0.78 + std::sin(phase * 4.0 * pi) * 0.12) * fade);
    const double saw = 2.0 * phase - 1.0;
    return (float)((fundamental * 0.72 + saw * 0.18 + std::sin(phase * 4.0 * pi) * 0.10) * fade);
}
}

bool renderProject(const core::Project& project, double sampleRate,
                   juce::AudioBuffer<float>& destination, std::string& error)
{
    error.clear();
    if (const auto validation = core::validateProject(project); !validation.empty()) {
        error = "Invalid project: " + validation;
        return false;
    }
    if (!std::isfinite(sampleRate) || sampleRate < 8000.0 || sampleRate > 384000.0) {
        error = "Sample rate must be between 8000 and 384000 Hz.";
        return false;
    }

    long double maxEndSeconds = 0.0;
    for (const auto& track : project.tracks) {
        for (const auto& clip : track.clips) {
            for (const auto& note : clip.notes) {
                const long double endTick = (long double)clip.startTick + note.startTick + note.lengthTicks;
                const long double seconds = endTick * 60.0L /
                    ((long double)project.ppq * (long double)project.tempoBpm);
                maxEndSeconds = std::max(maxEndSeconds, seconds);
            }
        }
    }

    const long double frames = std::ceil(maxEndSeconds * sampleRate) + sampleRate * 0.25L;
    if (frames <= 0 || frames > (long double)sampleRate * 60.0L * 20.0L) {
        error = "Rendered project duration exceeds the 20-minute safety limit.";
        return false;
    }

    destination.setSize(2, (int)frames, false, true, false);
    destination.clear();

    const bool hasSolo = std::any_of(project.tracks.begin(), project.tracks.end(),
                                     [](const core::Track& t) { return t.solo && !t.muted; });
    for (const auto& track : project.tracks) {
        if (track.muted || track.type == core::TrackType::Audio || track.type == core::TrackType::Bus ||\n            (hasSolo && !track.solo))
            continue;

        const float gain = juce::Decibels::decibelsToGain(track.gainDb);
        const float pan = juce::jlimit(-1.0f, 1.0f, track.pan);
        const float leftGain = gain * std::sqrt(0.5f * (1.0f - pan));
        const float rightGain = gain * std::sqrt(0.5f * (1.0f + pan));

        for (const auto& clip : track.clips) {
            for (const auto& note : clip.notes) {
                const long double startTick = (long double)clip.startTick + note.startTick;
                const long double startSeconds = startTick * 60.0L /
                    ((long double)project.ppq * (long double)project.tempoBpm);
                const long double lengthSeconds = (long double)note.lengthTicks * 60.0L /
                    ((long double)project.ppq * (long double)project.tempoBpm);
                const int start = (int)std::llround(startSeconds * sampleRate);
                const int count = juce::jmin((int)std::ceil(lengthSeconds * sampleRate),
                                              destination.getNumSamples() - start);
                if (start < 0 || count <= 0)
                    continue;

                const double frequency = juce::MidiMessage::getMidiNoteInHertz(note.noteNumber);
                const float velocity = (float)note.velocity / 127.0f;
                const double duration = (double)count / sampleRate;
                double phase = 0.0;
                for (int i = 0; i < count; ++i) {
                    const double t = (double)i / sampleRate;
                    const float sample = instrumentSample(track.type, note.noteNumber, t,
                                                          duration, frequency, sampleRate, phase) *
                                         velocity * 0.72f;
                    phase += frequency / sampleRate;
                    if (phase >= 1.0)
                        phase -= std::floor(phase);
                    destination.addSample(0, start + i, sample * leftGain);
                    destination.addSample(1, start + i, sample * rightGain);
                }
            }
        }
    }
    return true;
}

} // namespace kubilay::audio
