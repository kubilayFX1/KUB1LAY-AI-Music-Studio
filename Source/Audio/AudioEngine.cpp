#include "AudioEngine.h"
#include "SamplePlayer.h"
#include "../IO/AudioFileIO.h"

#include <algorithm>
#include <cmath>
#include <memory>
#include <unordered_map>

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
    const double fade = envelope(time, duration, 0.008, type == core::TrackType::Drums ? 0.12 : 0.18);
    if (type == core::TrackType::Drums) {
        if (note == 36 || note == 35) {
            const double f = 48.0 + 105.0 * std::exp(-time * 28.0);
            phase += f / sampleRate;
            if (phase >= 1.0) phase -= std::floor(phase);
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

    const double fundamental = std::sin(phase * 2.0 * pi);
    if (type == core::TrackType::Bass)
        return (float)((fundamental * 0.78 + std::sin(phase * 4.0 * pi) * 0.12) * fade);
    const double saw = 2.0 * phase - 1.0;
    return (float)((fundamental * 0.72 + saw * 0.18 + std::sin(phase * 4.0 * pi) * 0.10) * fade);
}

const core::Asset* findAsset(const core::Project& project, const std::string& id)
{
    const auto found = std::find_if(project.assets.begin(), project.assets.end(),
        [&id](const core::Asset& asset) { return asset.id == id; });
    return found == project.assets.end() ? nullptr : &*found;
}
}

bool renderProject(const core::Project& project, double sampleRate,
                   const juce::File& assetDirectory,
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
            if (track.type == core::TrackType::Audio && !clip.sourceAssetId.empty()) {
                const long double endTick = (long double)clip.startTick + clip.lengthTicks;
                const long double seconds = endTick * 60.0L /
                    ((long double)project.ppq * (long double)project.tempoBpm);
                maxEndSeconds = std::max(maxEndSeconds, seconds);
            }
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

    // Decode each referenced file once per render. The cache is local to this offline
    // operation, so no disk I/O or allocation is introduced into a live audio callback.
    std::unordered_map<std::string, std::unique_ptr<SamplePlayer>> sampleCache;
    struct DecodedAudio
    {
        juce::AudioBuffer<float> samples;
        double sampleRate = 44100.0;
    };
    std::unordered_map<std::string, std::unique_ptr<DecodedAudio>> audioCache;
    const bool hasSolo = std::any_of(project.tracks.begin(), project.tracks.end(),
                                     [](const core::Track& t) { return t.solo && !t.muted; });
    std::vector<std::unique_ptr<juce::AudioBuffer<float>>> trackBuffers(project.tracks.size());
    std::unordered_map<std::string, std::size_t> trackIndices;
    for (std::size_t i = 0; i < project.tracks.size(); ++i)
        trackIndices.emplace(project.tracks[i].id, i);

    for (std::size_t trackIndex = 0; trackIndex < project.tracks.size(); ++trackIndex) {
        const auto& track = project.tracks[trackIndex];
        if (track.muted || track.type == core::TrackType::Bus)
            continue;

        // Render each source track independently; routing and Bus processing happen
        // after source generation so Bus order in the project does not affect audio.
        trackBuffers[trackIndex] = std::make_unique<juce::AudioBuffer<float>>(2, destination.getNumSamples());
        trackBuffers[trackIndex]->clear();
        auto& trackBuffer = *trackBuffers[trackIndex];

        const float gain = juce::Decibels::decibelsToGain(track.gainDb);
        const float pan = juce::jlimit(-1.0f, 1.0f, track.pan);
        const float leftGain = gain * std::sqrt(0.5f * (1.0f - pan));
        const float rightGain = gain * std::sqrt(0.5f * (1.0f + pan));

        if (track.type == core::TrackType::Audio) {
            for (const auto& clip : track.clips) {
                if (clip.sourceAssetId.empty())
                    continue;
                auto cached = audioCache.find(clip.sourceAssetId);
                if (cached == audioCache.end()) {
                    const auto* asset = findAsset(project, clip.sourceAssetId);
                    if (asset == nullptr) {
                        error = "Audio clip references an unknown project asset: " + clip.sourceAssetId;
                        return false;
                    }
                    const auto file = assetDirectory.getChildFile(juce::String(asset->relativePath));
                    auto decoded = std::make_unique<DecodedAudio>();
                    AudioFileInfo info;
                    if (!decodeAudioFile(file, decoded->samples, info, error)) {
                        error = "Could not decode audio clip asset '" + asset->relativePath + "': " + error;
                        return false;
                    }
                    decoded->sampleRate = info.sampleRate;
                    cached = audioCache.emplace(clip.sourceAssetId, std::move(decoded)).first;
                }
                const auto& source = cached->second->samples;
                const double sourceRate = cached->second->sampleRate;
                if (source.getNumChannels() <= 0 || source.getNumSamples() <= 0 ||
                    !std::isfinite(sourceRate) || sourceRate <= 0.0) {
                    error = "Audio clip asset contains no usable audio samples.";
                    return false;
                }
                const long double clipStartSeconds = (long double)clip.startTick * 60.0L /
                    ((long double)project.ppq * (long double)project.tempoBpm);
                const long double clipDurationSeconds = (long double)clip.lengthTicks * 60.0L /
                    ((long double)project.ppq * (long double)project.tempoBpm);
                const auto startFrame = static_cast<std::int64_t>(std::llround(clipStartSeconds * sampleRate));
                const auto clipFrames = static_cast<std::int64_t>(std::ceil(clipDurationSeconds * sampleRate));
                const auto availableFrames = static_cast<std::int64_t>(
                    std::ceil((long double)source.getNumSamples() * sampleRate / sourceRate));
                if (startFrame < 0 || startFrame >= destination.getNumSamples() || clipFrames <= 0)
                    continue;
                const auto framesToMix = static_cast<int>(std::min({
                    clipFrames, availableFrames,
                    static_cast<std::int64_t>(destination.getNumSamples()) - startFrame
                }));
                const int sourceChannels = source.getNumChannels();
                for (int frame = 0; frame < framesToMix; ++frame) {
                    const double sourcePosition = (double)frame * sourceRate / sampleRate;
                    const int index0 = juce::jlimit(0, source.getNumSamples() - 1,
                                                    static_cast<int>(sourcePosition));
                    const int index1 = juce::jmin(index0 + 1, source.getNumSamples() - 1);
                    const float fraction = static_cast<float>(sourcePosition - index0);
                    const float left = source.getSample(0, index0) +
                        (source.getSample(0, index1) - source.getSample(0, index0)) * fraction;
                    const float right = sourceChannels > 1
                        ? source.getSample(1, index0) +
                          (source.getSample(1, index1) - source.getSample(1, index0)) * fraction
                        : left;
                    trackBuffer.addSample(0, static_cast<int>(startFrame) + frame, left * leftGain);
                    trackBuffer.addSample(1, static_cast<int>(startFrame) + frame, right * rightGain);
                }
            }
            continue;
        }

        for (const auto& clip : track.clips) {
            SamplePlayer* clipSample = nullptr;
            if (!clip.sourceAssetId.empty()) {
                auto cached = sampleCache.find(clip.sourceAssetId);
                if (cached == sampleCache.end()) {
                    const auto* asset = findAsset(project, clip.sourceAssetId);
                    if (asset == nullptr) {
                        error = "Clip references an unknown sample asset: " + clip.sourceAssetId;
                        return false;
                    }
                    const auto file = assetDirectory.getChildFile(juce::String(asset->relativePath));
                    auto player = std::make_unique<SamplePlayer>();
                    if (!player->load(file, error)) {
                        error = "Could not load sample asset '" + asset->relativePath + "': " + error;
                        return false;
                    }
                    cached = sampleCache.emplace(clip.sourceAssetId, std::move(player)).first;
                }
                clipSample = cached->second.get();
            }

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

                const float velocity = (float)note.velocity / 127.0f;
                if (clipSample != nullptr) {
                    juce::AudioBuffer<float> sampleAudio;
                    if (!clipSample->renderNote((int)note.noteNumber, 60, sampleRate,
                                                velocity * 0.72f, sampleAudio, error)) {
                        error = "Sample note rendering failed: " + error;
                        return false;
                    }
                    // This first integration treats MIDI note length as a gate. Longer
                    // one-shot samples are cut at note-off; shorter samples naturally end.
                    const int mixCount = juce::jmin(count, sampleAudio.getNumSamples());
                    for (int i = 0; i < mixCount; ++i) {
                        trackBuffer.addSample(0, start + i, sampleAudio.getSample(0, i) * leftGain);
                        trackBuffer.addSample(1, start + i, sampleAudio.getSample(1, i) * rightGain);
                    }
                    continue;
                }

                const double frequency = juce::MidiMessage::getMidiNoteInHertz(note.noteNumber);
                const double duration = (double)count / sampleRate;
                double phase = 0.0;
                for (int i = 0; i < count; ++i) {
                    const double t = (double)i / sampleRate;
                    const float sample = instrumentSample(track.type, note.noteNumber, t,
                                                          duration, frequency, sampleRate, phase) *
                                         velocity * 0.72f;
                    if (track.type != core::TrackType::Drums) {
                        phase += frequency / sampleRate;
                        if (phase >= 1.0)
                            phase -= std::floor(phase);
                    }
                    trackBuffer.addSample(0, start + i, sample * leftGain);
                    trackBuffer.addSample(1, start + i, sample * rightGain);
                }
            }
        }
    }

    // Route every rendered source through its Bus chain. Bus processing is applied
    // once per signal path, allowing nested buses while keeping routing deterministic.
    for (std::size_t sourceIndex = 0; sourceIndex < project.tracks.size(); ++sourceIndex) {
        const auto& sourceTrack = project.tracks[sourceIndex];
        if (!trackBuffers[sourceIndex])
            continue;

        std::vector<const core::Track*> busChain;
        std::string nextBusId = sourceTrack.outputBusId;
        bool pathMuted = false;
        bool pathHasSolo = sourceTrack.solo && !sourceTrack.muted;
        while (!nextBusId.empty()) {
            const auto found = trackIndices.find(nextBusId);
            if (found == trackIndices.end())
                break; // Project validation has already rejected this case.
            const auto& bus = project.tracks[found->second];
            busChain.push_back(&bus);
            pathMuted = pathMuted || bus.muted;
            pathHasSolo = pathHasSolo || (bus.solo && !bus.muted);
            nextBusId = bus.outputBusId;
        }

        if (pathMuted || (hasSolo && !pathHasSolo))
            continue;

        float pathLeftGain = 1.0f;
        float pathRightGain = 1.0f;
        for (const auto* bus : busChain) {
            const float busGain = juce::Decibels::decibelsToGain(bus->gainDb);
            const float busPan = juce::jlimit(-1.0f, 1.0f, bus->pan);
            pathLeftGain *= busGain * std::sqrt(0.5f * (1.0f - busPan));
            pathRightGain *= busGain * std::sqrt(0.5f * (1.0f + busPan));
        }

        const auto& source = *trackBuffers[sourceIndex];
        for (int frame = 0; frame < destination.getNumSamples(); ++frame) {
            destination.addSample(0, frame, source.getSample(0, frame) * pathLeftGain);
            destination.addSample(1, frame, source.getSample(1, frame) * pathRightGain);
        }
    }
    const float masterGain = juce::Decibels::decibelsToGain(project.masterGainDb);
    destination.applyGain(masterGain);
    return true;
}

bool renderProject(const core::Project& project, double sampleRate,
                   juce::AudioBuffer<float>& destination, std::string& error)
{
    return renderProject(project, sampleRate, juce::File::getCurrentWorkingDirectory(),
                         destination, error);
}

} // namespace kubilay::audio
