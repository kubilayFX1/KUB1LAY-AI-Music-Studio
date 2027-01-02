#include "AudioAnalysis.h"

#include <algorithm>
#include <cmath>
#include <limits>

namespace kubilay::analysis {

bool prepareMonoAnalysisBuffer(const float* const* channelData,
                               std::size_t channelCount,
                               std::size_t frameCount,
                               double sampleRate,
                               MonoAnalysisBuffer& destination,
                               std::string& error) {
    if (channelData == nullptr || channelCount == 0 || channelCount > 32) {
        error = "Audio analysis requires between 1 and 32 valid channels.";
        return false;
    }
    if (frameCount == 0 || !std::isfinite(sampleRate) ||
        sampleRate < 1000.0 || sampleRate > 768000.0) {
        error = "Audio analysis requires frames and a sample rate between 1000 and 768000 Hz.";
        return false;
    }

    MonoAnalysisBuffer candidate;
    candidate.samples.assign(frameCount, 0.0f);
    candidate.sampleRate = sampleRate;
    candidate.sourceChannelCount = channelCount;

    std::size_t strongestChannel = 0;
    double strongestEnergy = -1.0;
    for (std::size_t channel = 0; channel < channelCount; ++channel) {
        if (channelData[channel] == nullptr) {
            error = "Audio analysis channel data must not be null.";
            return false;
        }

        double energy = 0.0;
        for (std::size_t frame = 0; frame < frameCount; ++frame) {
            const float sample = channelData[channel][frame];
            if (!std::isfinite(sample)) {
                error = "Audio analysis input contains a non-finite sample.";
                return false;
            }
            energy += static_cast<double>(sample) * sample;
            candidate.samples[frame] += sample / static_cast<float>(channelCount);
        }
        if (energy > strongestEnergy) {
            strongestEnergy = energy;
            strongestChannel = channel;
        }
    }

    double foldedEnergy = 0.0;
    for (const float sample : candidate.samples)
        foldedEnergy += static_cast<double>(sample) * sample;

    // Avoid losing a reference track when its stereo channels cancel in mono.
    if (channelCount > 1 && strongestEnergy > 1.0e-20 &&
        foldedEnergy < strongestEnergy * 0.01) {
        std::copy(channelData[strongestChannel],
                  channelData[strongestChannel] + frameCount,
                  candidate.samples.begin());
    }

    destination = std::move(candidate);
    error.clear();
    return true;
}


bool buildAnalysisFrames(const MonoAnalysisBuffer& source,
                         std::size_t windowSize,
                         std::size_t hopSize,
                         std::vector<AnalysisFrame>& destination,
                         std::string& error) {
    if (!std::isfinite(source.sampleRate) || source.sampleRate < 1000.0 ||
        source.sampleRate > 768000.0) {
        error = "Analysis frames require a valid source sample rate.";
        return false;
    }
    if (windowSize < 2 || hopSize == 0 || windowSize > source.samples.size()) {
        error = "Analysis window must contain at least two samples and fit the source; hop size must be positive.";
        return false;
    }

    const std::size_t frameCount = 1 + (source.samples.size() - windowSize) / hopSize;
    std::vector<AnalysisFrame> candidate;
    candidate.reserve(frameCount);

    for (std::size_t frameIndex = 0; frameIndex < frameCount; ++frameIndex) {
        const std::size_t start = frameIndex * hopSize;
        double energy = 0.0;
        float peak = 0.0f;
        std::size_t crossings = 0;
        float previous = source.samples[start];

        for (std::size_t i = 0; i < windowSize; ++i) {
            const float sample = source.samples[start + i];
            if (!std::isfinite(sample)) {
                error = "Analysis source contains a non-finite sample.";
                return false;
            }
            energy += static_cast<double>(sample) * sample;
            peak = std::max(peak, std::abs(sample));
            if (i > 0 && ((previous < 0.0f && sample >= 0.0f) ||
                          (previous > 0.0f && sample <= 0.0f)))
                ++crossings;
            previous = sample;
        }

        AnalysisFrame frame;
        frame.startSample = start;
        frame.startTimeSeconds = static_cast<double>(start) / source.sampleRate;
        frame.rms = static_cast<float>(std::sqrt(energy / static_cast<double>(windowSize)));
        frame.peak = peak;
        frame.zeroCrossingRate = static_cast<float>(crossings) /
                                 static_cast<float>(windowSize - 1);
        candidate.push_back(frame);
    }

    destination.swap(candidate);
    error.clear();
    return true;
}


bool detectOnsets(const std::vector<AnalysisFrame>& frames,
                  float thresholdMultiplier,
                  std::size_t minSeparationFrames,
                  std::vector<OnsetEvent>& destination,
                  std::string& error) {
    if (!std::isfinite(thresholdMultiplier) || thresholdMultiplier < 0.0f ||
        minSeparationFrames == 0) {
        error = "Onset detection requires a non-negative finite threshold and positive minimum separation.";
        return false;
    }
    if (frames.size() < 3) {
        error = "Onset detection requires at least three analysis frames.";
        return false;
    }

    std::vector<float> flux(frames.size(), 0.0f);
    double sum = 0.0;
    double sumSquares = 0.0;
    for (std::size_t i = 0; i < frames.size(); ++i) {
        const auto& frame = frames[i];
        if (!std::isfinite(frame.rms) || frame.rms < 0.0f ||
            !std::isfinite(frame.startTimeSeconds) || frame.startTimeSeconds < 0.0 ||
            (i > 0 && (frame.startSample <= frames[i - 1].startSample ||
                       frame.startTimeSeconds <= frames[i - 1].startTimeSeconds))) {
            error = "Onset detection received invalid or non-monotonic analysis frames.";
            return false;
        }
        if (i > 0) {
            flux[i] = std::max(0.0f, frame.rms - frames[i - 1].rms);
            sum += flux[i];
            sumSquares += static_cast<double>(flux[i]) * flux[i];
        }
    }

    const double count = static_cast<double>(frames.size() - 1);
    const double mean = sum / count;
    const double variance = std::max(0.0, sumSquares / count - mean * mean);
    const double threshold = mean + static_cast<double>(thresholdMultiplier) * std::sqrt(variance);

    std::vector<OnsetEvent> candidate;
    std::size_t lastAccepted = 0;
    bool hasAccepted = false;
    for (std::size_t i = 1; i + 1 < frames.size(); ++i) {
        if (static_cast<double>(flux[i]) <= threshold ||
            flux[i] < flux[i - 1] || flux[i] <= flux[i + 1])
            continue;
        if (hasAccepted && i - lastAccepted < minSeparationFrames)
            continue;

        candidate.push_back(OnsetEvent{i, frames[i].startSample,
                                       frames[i].startTimeSeconds, flux[i]});
        lastAccepted = i;
        hasAccepted = true;
    }

    destination.swap(candidate);
    error.clear();
    return true;
}


bool estimateTempo(const std::vector<OnsetEvent>& onsets,
                   double minimumBpm,
                   double maximumBpm,
                   TempoEstimate& destination,
                   std::string& error) {
    if (!std::isfinite(minimumBpm) || !std::isfinite(maximumBpm) ||
        minimumBpm < 30.0 || maximumBpm > 300.0 ||
        minimumBpm >= maximumBpm) {
        error = "Tempo estimation requires a valid BPM range between 30 and 300.";
        return false;
    }
    if (onsets.size() < 3) {
        error = "Tempo estimation requires at least three onset events.";
        return false;
    }

    for (std::size_t i = 0; i < onsets.size(); ++i) {
        if (!std::isfinite(onsets[i].timeSeconds) || onsets[i].timeSeconds < 0.0 ||
            !std::isfinite(onsets[i].strength) || onsets[i].strength < 0.0f ||
            (i > 0 && onsets[i].timeSeconds <= onsets[i - 1].timeSeconds)) {
            error = "Tempo estimation requires finite, increasing onset times and finite non-negative strengths.";
            return false;
        }
    }

    struct Interval { double seconds; double weight; };
    std::vector<Interval> intervals;
    // Keep longer gaps: real performances can contain several missed attacks
    // between detected onsets. The BPM range provides a bounded, musical limit.
    const double maximumIntervalSeconds = std::max(3.0, 8.0 * 60.0 / minimumBpm);
    for (std::size_t i = 1; i < onsets.size(); ++i) {
        const double delta = onsets[i].timeSeconds - onsets[i - 1].timeSeconds;
        if (delta >= 0.20 && delta <= maximumIntervalSeconds) {
            const double leftStrength = static_cast<double>(onsets[i - 1].strength);
            const double rightStrength = static_cast<double>(onsets[i].strength);
            intervals.push_back({delta, std::sqrt(leftStrength * rightStrength)});
        }
    }
    if (intervals.size() < 2) {
        error = "Tempo estimation requires at least two usable onset intervals.";
        return false;
    }

    // Stronger attacks contribute more to the pulse fit. If callers do not
    // provide strengths, preserve the previous uniform-weight behaviour.
    double maximumStrengthWeight = 0.0;
    for (const auto& interval : intervals)
        maximumStrengthWeight = std::max(maximumStrengthWeight, interval.weight);
    if (maximumStrengthWeight <= 1.0e-12) {
        for (auto& interval : intervals)
            interval.weight = 1.0;
    } else {
        for (auto& interval : intervals)
            interval.weight = std::clamp(interval.weight / maximumStrengthWeight, 0.05, 1.0);
    }

    double bestBpm = 0.0;
    double bestScore = -1.0;
    double bestTotalWeight = 0.0;
    double bestSingleBeatSupport = -1.0;
    for (const auto& seed : intervals) {
        for (int multiple = 1; multiple <= 8; ++multiple) {
            const double seedBpm = 60.0 * multiple / seed.seconds;
            if (seedBpm < minimumBpm || seedBpm > maximumBpm)
                continue;

            const double seedBeatSeconds = 60.0 / seedBpm;
            double weightedBeatNumerator = 0.0;
            double weightedBeatDenominator = 0.0;
            // Reject intervals that do not plausibly fit the seed pulse before
            // refinement. False-positive onsets otherwise split one beat into
            // two misleading short intervals and pull the least-squares fit.
            const double seedInlierTolerance = std::max(0.04, seedBeatSeconds * 0.12);
            for (const auto& interval : intervals) {
                const int beats = static_cast<int>(std::round(interval.seconds / seedBeatSeconds));
                if (beats < 1 || beats > 8)
                    continue;
                const double residual = std::abs(interval.seconds - beats * seedBeatSeconds);
                if (residual > seedInlierTolerance)
                    continue;
                const double weight = interval.weight / std::sqrt(static_cast<double>(beats));
                weightedBeatNumerator += weight * beats * interval.seconds;
                weightedBeatDenominator += weight * beats * beats;
            }
            if (weightedBeatDenominator <= 0.0)
                continue;

            // Refine only from pulse-consistent intervals, limiting the effect
            // of spurious onset detections while retaining weighted least squares.
            const double beatSeconds = weightedBeatNumerator / weightedBeatDenominator;
            const double candidateBpm = 60.0 / beatSeconds;
            if (!std::isfinite(candidateBpm) ||
                candidateBpm < minimumBpm || candidateBpm > maximumBpm)
                continue;

            const double tolerance = std::max(0.025, beatSeconds * 0.08);
            double score = 0.0;
            double totalWeight = 0.0;
            double singleBeatSupport = 0.0;
            for (const auto& interval : intervals) {
                const int beats = static_cast<int>(std::round(interval.seconds / beatSeconds));
                if (beats < 1 || beats > 8)
                    continue;
                const double residual = std::abs(interval.seconds - beats * beatSeconds);
                const double normalized = residual / tolerance;
                const double fit = std::exp(-0.5 * normalized * normalized);
                const double weight = interval.weight / std::sqrt(static_cast<double>(beats));
                score += fit * weight;
                totalWeight += weight;
                if (beats == 1)
                    singleBeatSupport += fit * interval.weight;
            }
            // When two tempo candidates explain the same intervals equally well,
            // prefer the pulse supported by direct beat-to-beat attacks rather
            // than one that treats every detected interval as a skipped beat.
            const double singleBeatSupportRatio = totalWeight > 0.0
                ? singleBeatSupport / totalWeight : 0.0;
            const double scoreTolerance = 1.0e-9;
            if (totalWeight > 0.0 &&
                (score > bestScore + scoreTolerance ||
                 (std::abs(score - bestScore) <= scoreTolerance &&
                  singleBeatSupportRatio > bestSingleBeatSupport))) {
                bestScore = score;
                bestTotalWeight = totalWeight;
                bestSingleBeatSupport = singleBeatSupportRatio;
                bestBpm = candidateBpm;
            }
        }
    }

    if (bestBpm == 0.0 || bestTotalWeight <= 0.0) {
        error = "No tempo candidate was found in the requested BPM range.";
        return false;
    }

    TempoEstimate candidate;
    candidate.bpm = bestBpm;
    candidate.confidence = static_cast<float>(std::clamp(bestScore / bestTotalWeight, 0.0, 1.0));
    candidate.intervalCount = intervals.size();
    destination = candidate;
    error.clear();
    return true;
}



bool estimateBeatGrid(const std::vector<OnsetEvent>& onsets,
                      const TempoEstimate& tempo,
                      BeatGrid& destination,
                      std::string& error) {
    if (!std::isfinite(tempo.bpm) || tempo.bpm < 30.0 || tempo.bpm > 300.0 ||
        !std::isfinite(tempo.confidence) || tempo.confidence < 0.0f ||
        tempo.confidence > 1.0f) {
        error = "Beat-grid estimation requires a valid tempo estimate.";
        return false;
    }
    if (onsets.size() < 2) {
        error = "Beat-grid estimation requires at least two onset events.";
        return false;
    }

    for (std::size_t i = 0; i < onsets.size(); ++i) {
        if (!std::isfinite(onsets[i].timeSeconds) || onsets[i].timeSeconds < 0.0 ||
            !std::isfinite(onsets[i].strength) || onsets[i].strength < 0.0f ||
            (i > 0 && onsets[i].timeSeconds <= onsets[i - 1].timeSeconds)) {
            error = "Beat-grid estimation requires finite, increasing onset times and finite non-negative strengths.";
            return false;
        }
    }

    const double beatSeconds = 60.0 / tempo.bpm;
    const double tolerance = std::max(0.025, beatSeconds * 0.12);
    double maximumStrength = 0.0;
    for (const auto& onset : onsets)
        maximumStrength = std::max(maximumStrength, static_cast<double>(onset.strength));

    double phase = 0.0;
    double bestScore = -1.0;
    double totalWeight = 0.0;
    for (const auto& onset : onsets) {
        const double weight = maximumStrength > 1.0e-12
            ? std::max(0.05, static_cast<double>(onset.strength) / maximumStrength)
            : 1.0;
        totalWeight += weight;
        double candidatePhase = std::fmod(onset.timeSeconds, beatSeconds);
        if (candidatePhase < 0.0)
            candidatePhase += beatSeconds;

        double score = 0.0;
        for (const auto& other : onsets) {
            const double otherWeight = maximumStrength > 1.0e-12
                ? std::max(0.05, static_cast<double>(other.strength) / maximumStrength)
                : 1.0;
            double distance = std::abs(std::fmod(other.timeSeconds, beatSeconds) -
                                       candidatePhase);
            distance = std::min(distance, beatSeconds - distance);
            const double normalized = distance / tolerance;
            score += otherWeight * std::exp(-0.5 * normalized * normalized);
        }
        if (score > bestScore) {
            bestScore = score;
            phase = candidatePhase;
        }
    }

    const double firstTime = onsets.front().timeSeconds;
    const double lastTime = onsets.back().timeSeconds;
    const double firstIndex = std::ceil((firstTime - phase) / beatSeconds - 1.0e-9);
    const double lastIndex = std::floor((lastTime - phase) / beatSeconds + 1.0e-9);
    if (!std::isfinite(firstIndex) || !std::isfinite(lastIndex) ||
        lastIndex < firstIndex || lastIndex - firstIndex > 100000.0) {
        error = "Beat-grid range is empty or exceeds the supported 100000-beat limit.";
        return false;
    }

    BeatGrid candidate;
    candidate.bpm = tempo.bpm;
    candidate.phaseSeconds = phase;
    // Beat-grid confidence cannot exceed the confidence of the tempo estimate
    // that defines its beat interval.
    candidate.confidence = static_cast<float>(std::clamp(bestScore / totalWeight, 0.0, 1.0)) *
                           tempo.confidence;
    candidate.beatTimesSeconds.reserve(static_cast<std::size_t>(lastIndex - firstIndex + 1.0));
    for (double index = firstIndex; index <= lastIndex; index += 1.0)
        candidate.beatTimesSeconds.push_back(phase + index * beatSeconds);

    if (candidate.beatTimesSeconds.size() < 2) {
        error = "Beat-grid estimation found fewer than two beat positions in the onset range.";
        return false;
    }

    destination = std::move(candidate);
    error.clear();
    return true;
}



bool estimateBarGrid(const std::vector<OnsetEvent>& onsets,
                     const BeatGrid& beatGrid,
                     std::size_t beatsPerBar,
                     BarGrid& destination,
                     std::string& error) {
    if (beatsPerBar < 2 || beatsPerBar > 12 ||
        !std::isfinite(beatGrid.bpm) || beatGrid.bpm < 30.0 || beatGrid.bpm > 300.0 ||
        !std::isfinite(beatGrid.phaseSeconds) || beatGrid.phaseSeconds < 0.0 ||
        !std::isfinite(beatGrid.confidence) || beatGrid.confidence < 0.0f ||
        beatGrid.confidence > 1.0f || beatGrid.beatTimesSeconds.size() < beatsPerBar * 2) {
        error = "Bar-grid estimation requires a valid beat grid and between 2 and 12 beats per bar.";
        return false;
    }

    const double beatSeconds = 60.0 / beatGrid.bpm;
    if (beatGrid.phaseSeconds >= beatSeconds) {
        error = "Bar-grid estimation requires a beat phase within one beat interval.";
        return false;
    }
    for (std::size_t i = 0; i < beatGrid.beatTimesSeconds.size(); ++i) {
        const double time = beatGrid.beatTimesSeconds[i];
        if (!std::isfinite(time) || time < 0.0 ||
            (i > 0 && std::abs((time - beatGrid.beatTimesSeconds[i - 1]) - beatSeconds) > 1.0e-5)) {
            error = "Bar-grid estimation requires finite, evenly spaced beat positions.";
            return false;
        }
    }
    const double firstBeatOffset = (beatGrid.beatTimesSeconds.front() - beatGrid.phaseSeconds) /
                                   beatSeconds;
    if (!std::isfinite(firstBeatOffset) ||
        std::abs(firstBeatOffset - std::round(firstBeatOffset)) > 1.0e-5) {
        error = "Bar-grid beat positions must align with the declared beat phase.";
        return false;
    }
    for (std::size_t i = 0; i < onsets.size(); ++i) {
        if (!std::isfinite(onsets[i].timeSeconds) || onsets[i].timeSeconds < 0.0 ||
            !std::isfinite(onsets[i].strength) || onsets[i].strength < 0.0f ||
            (i > 0 && onsets[i].timeSeconds <= onsets[i - 1].timeSeconds)) {
            error = "Bar-grid estimation requires finite, increasing onset times and finite non-negative strengths.";
            return false;
        }
    }
    if (onsets.empty()) {
        error = "Bar-grid estimation requires onset accents.";
        return false;
    }

    std::vector<double> accentByBeat(beatGrid.beatTimesSeconds.size(), 0.0);
    for (const auto& onset : onsets) {
        const double relative = (onset.timeSeconds - beatGrid.beatTimesSeconds.front()) / beatSeconds;
        // Ignore attacks outside the observed beat range before converting to
        // an integer index. Finite timestamps can still exceed long long range.
        if (relative < -0.5 ||
            relative > static_cast<double>(accentByBeat.size() - 1) + 0.5)
            continue;
        const long long nearest = static_cast<long long>(std::llround(relative));
        if (nearest < 0 || static_cast<std::size_t>(nearest) >= accentByBeat.size())
            continue;
        const double beatTime = beatGrid.beatTimesSeconds[static_cast<std::size_t>(nearest)];
        if (std::abs(onset.timeSeconds - beatTime) <= std::max(0.04, beatSeconds * 0.18)) {
            // Multiple detections inside one beat-alignment window may be duplicate
            // attacks from the same transient. Keep the strongest observation so
            // detector clustering cannot manufacture extra metrical accent energy.
            auto& beatAccent = accentByBeat[static_cast<std::size_t>(nearest)];
            beatAccent = std::max(beatAccent, static_cast<double>(onset.strength));
        }
    }

    // Normalize accent energy inside each bar so one unusually loud bar
    // cannot overpower the repeated metrical pattern across quieter bars.
    std::vector<double> phaseScores(beatsPerBar, 0.0);
    std::vector<std::size_t> phaseCounts(beatsPerBar, 0);
    std::size_t activeBarCount = 0;
    std::size_t activeBeatCount = 0;
    const std::size_t completeBarCount = accentByBeat.size() / beatsPerBar;
    for (std::size_t bar = 0; bar < completeBarCount; ++bar) {
        const std::size_t firstBeat = bar * beatsPerBar;
        double barAccentTotal = 0.0;
        for (std::size_t phase = 0; phase < beatsPerBar; ++phase)
            barAccentTotal += accentByBeat[firstBeat + phase];
        if (barAccentTotal <= 1.0e-12)
            continue;
        ++activeBarCount;
        for (std::size_t phase = 0; phase < beatsPerBar; ++phase) {
            if (accentByBeat[firstBeat + phase] > 1.0e-12)
                ++activeBeatCount;
            phaseScores[phase] += accentByBeat[firstBeat + phase] / barAccentTotal;
            ++phaseCounts[phase];
        }
    }
    for (std::size_t phase = 0; phase < beatsPerBar; ++phase) {
        if (phaseCounts[phase] > 0)
            phaseScores[phase] /= static_cast<double>(phaseCounts[phase]);
    }

    std::size_t bestPhase = 0;
    double bestScore = -1.0;
    double secondScore = -1.0;
    for (std::size_t phase = 0; phase < beatsPerBar; ++phase) {
        if (phaseScores[phase] > bestScore) {
            secondScore = bestScore;
            bestScore = phaseScores[phase];
            bestPhase = phase;
        } else if (phaseScores[phase] > secondScore) {
            secondScore = phaseScores[phase];
        }
    }
    if (bestScore <= 1.0e-12) {
        error = "Bar-grid estimation found no usable onset accents on the beat grid.";
        return false;
    }

    const double contrast = secondScore > 0.0
        ? (bestScore - secondScore) / bestScore : 1.0;
    BarGrid candidate;
    candidate.beatsPerBar = beatsPerBar;
    candidate.downbeatBeatIndex = bestPhase;
    // Bar confidence is bounded by the confidence of the beat grid it depends on.
    const double evidenceCoverage = completeBarCount > 0
        ? static_cast<double>(activeBarCount) / static_cast<double>(completeBarCount)
        : 0.0;
    const double beatEvidenceCoverage = activeBarCount > 0
        ? static_cast<double>(activeBeatCount) /
          static_cast<double>(activeBarCount * beatsPerBar)
        : 0.0;
    candidate.confidence = static_cast<float>(std::clamp(contrast, 0.0, 1.0) *
                                               evidenceCoverage * beatEvidenceCoverage) *
                           beatGrid.confidence;

    // Only publish bars whose full beat range is present. A final downbeat
    // near the end of the clip is not a complete bar and must not be exposed
    // as a usable arrangement boundary.
    for (std::size_t beat = bestPhase;
         beat + beatsPerBar <= beatGrid.beatTimesSeconds.size();
         beat += beatsPerBar) {
        candidate.barStartTimesSeconds.push_back(beatGrid.beatTimesSeconds[beat]);
    }

    if (candidate.barStartTimesSeconds.size() < 2) {
        error = "Bar-grid estimation found fewer than two bar starts in the available beat range.";
        return false;
    }

    destination = std::move(candidate);
    error.clear();
    return true;
}


bool analyzePitchClassProfile(const MonoAnalysisBuffer& source,
                              PitchClassProfile& destination,
                              std::string& error) {
    constexpr std::size_t windowSize = 4096;
    constexpr std::size_t hopSize = 2048;
    constexpr int firstMidiNote = 36;
    constexpr int lastMidiNote = 84;
    constexpr double pi = 3.14159265358979323846;

    if (!std::isfinite(source.sampleRate) || source.sampleRate < 4000.0 ||
        source.sampleRate > 768000.0 || source.samples.size() < windowSize) {
        error = "Pitch-class analysis requires at least 4096 samples and a sample rate between 4000 and 768000 Hz.";
        return false;
    }

    for (const float sample : source.samples) {
        if (!std::isfinite(sample)) {
            error = "Pitch-class analysis input contains a non-finite sample.";
            return false;
        }
    }

    const std::size_t frameCount = 1 + (source.samples.size() - windowSize) / hopSize;
    std::array<double, 12> accumulatedEnergy{};
    double totalEnergy = 0.0;

    for (std::size_t frame = 0; frame < frameCount; ++frame) {
        const std::size_t start = frame * hopSize;
        double windowEnergy = 0.0;
        for (std::size_t i = 0; i < windowSize; ++i) {
            const double hann = 0.5 - 0.5 * std::cos(
                2.0 * pi * static_cast<double>(i) / static_cast<double>(windowSize - 1));
            const double sample = static_cast<double>(source.samples[start + i]) * hann;
            windowEnergy += sample * sample;
        }
        if (windowEnergy <= 1.0e-18)
            continue;

        for (int midiNote = firstMidiNote; midiNote <= lastMidiNote; ++midiNote) {
            const double frequency = 440.0 * std::pow(2.0, (midiNote - 69) / 12.0);
            if (frequency >= source.sampleRate * 0.5)
                continue;
            const auto bin = static_cast<std::size_t>(std::llround(
                frequency * static_cast<double>(windowSize) / source.sampleRate));
            if (bin == 0 || bin >= windowSize / 2)
                continue;

            const double binFrequency = static_cast<double>(bin) * source.sampleRate /
                                        static_cast<double>(windowSize);
            const double coefficient = 2.0 * std::cos(
                2.0 * pi * binFrequency / source.sampleRate);
            double previous = 0.0;
            double previous2 = 0.0;
            for (std::size_t i = 0; i < windowSize; ++i) {
                const double hann = 0.5 - 0.5 * std::cos(
                    2.0 * pi * static_cast<double>(i) / static_cast<double>(windowSize - 1));
                const double sample = static_cast<double>(source.samples[start + i]) * hann;
                const double current = sample + coefficient * previous - previous2;
                previous2 = previous;
                previous = current;
            }
            const double power = std::max(0.0, previous * previous +
                previous2 * previous2 - coefficient * previous * previous2);
            accumulatedEnergy[static_cast<std::size_t>(midiNote % 12)] += power;
        }
        totalEnergy += windowEnergy;
    }

    double chromaTotal = 0.0;
    for (const double energy : accumulatedEnergy)
        chromaTotal += energy;
    if (!std::isfinite(chromaTotal) || chromaTotal <= 1.0e-12 || totalEnergy <= 1.0e-12) {
        error = "Pitch-class analysis found no usable tonal energy.";
        return false;
    }

    PitchClassProfile candidate;
    candidate.analyzedFrameCount = frameCount;
    for (std::size_t pitchClass = 0; pitchClass < candidate.normalizedEnergy.size(); ++pitchClass)
        candidate.normalizedEnergy[pitchClass] = static_cast<float>(
            accumulatedEnergy[pitchClass] / chromaTotal);

    destination = candidate;
    error.clear();
    return true;
}


bool estimateMusicalKey(const PitchClassProfile& profile,
                        KeyEstimate& destination,
                        std::string& error) {
    // Krumhansl-Schmuckler-style tonal profiles, ordered C through B.
    constexpr std::array<double, 12> majorTemplate = {
        6.35, 2.23, 3.48, 2.33, 4.38, 4.09,
        2.52, 5.19, 2.39, 3.66, 2.29, 2.88
    };
    constexpr std::array<double, 12> minorTemplate = {
        6.33, 2.68, 3.52, 5.38, 2.60, 3.53,
        2.54, 4.75, 3.98, 2.69, 3.34, 3.17
    };

    double profileMean = 0.0;
    for (const float value : profile.normalizedEnergy) {
        if (!std::isfinite(value) || value < 0.0f) {
            error = "Key estimation requires finite, non-negative chroma energies.";
            return false;
        }
        profileMean += value;
    }
    profileMean /= 12.0;
    if (profileMean <= 1.0e-12 || profile.analyzedFrameCount == 0) {
        error = "Key estimation requires a non-empty chroma profile.";
        return false;
    }

    std::array<double, 12> centeredProfile{};
    double profileVariance = 0.0;
    for (std::size_t i = 0; i < 12; ++i) {
        centeredProfile[i] = static_cast<double>(profile.normalizedEnergy[i]) - profileMean;
        profileVariance += centeredProfile[i] * centeredProfile[i];
    }
    if (profileVariance <= 1.0e-18) {
        error = "Key estimation cannot distinguish a uniform pitch-class profile.";
        return false;
    }

    struct Candidate {
        std::size_t tonic = 0;
        bool minor = false;
        double correlation = -2.0;
    };
    Candidate best;
    double secondBest = -2.0;
    const double profileNorm = std::sqrt(profileVariance);

    for (std::size_t tonic = 0; tonic < 12; ++tonic) {
        for (int mode = 0; mode < 2; ++mode) {
            const auto& tonalTemplate = mode == 0 ? majorTemplate : minorTemplate;
            double templateMean = 0.0;
            for (const double value : tonalTemplate)
                templateMean += value;
            templateMean /= 12.0;

            double covariance = 0.0;
            double templateVariance = 0.0;
            for (std::size_t pitch = 0; pitch < 12; ++pitch) {
                const double centeredTemplate =
                    tonalTemplate[(pitch + 12 - tonic) % 12] - templateMean;
                covariance += centeredProfile[pitch] * centeredTemplate;
                templateVariance += centeredTemplate * centeredTemplate;
            }
            const double correlation = covariance /
                (profileNorm * std::sqrt(templateVariance));
            if (correlation > best.correlation) {
                secondBest = best.correlation;
                best = Candidate{tonic, mode == 1, correlation};
            } else if (correlation > secondBest) {
                secondBest = correlation;
            }
        }
    }

    KeyEstimate candidate;
    candidate.tonicPitchClass = best.tonic;
    candidate.isMinor = best.minor;
    candidate.confidence = static_cast<float>(
        std::clamp((best.correlation + 1.0) * 0.5, 0.0, 1.0));
    candidate.runnerUpMargin = static_cast<float>(
        std::clamp(best.correlation - secondBest, 0.0, 1.0));
    destination = candidate;
    error.clear();
    return true;
}


bool estimateDiatonicScale(const PitchClassProfile& profile,
                           ScaleEstimate& destination,
                           std::string& error) {
    // Modal pitch-class profiles are expressed by scale degree relative to the tonic.
    // Tonic and fifth carry the strongest structural weight; the remaining weights
    // distinguish the characteristic intervals of each diatonic mode.
    constexpr std::array<std::array<double, 7>, 7> modeWeights = {{
        {{6.0, 2.5, 4.5, 2.8, 5.2, 3.2, 3.8}}, // Ionian
        {{6.0, 2.5, 4.0, 3.0, 5.2, 3.8, 3.6}}, // Dorian
        {{6.0, 3.8, 2.8, 4.0, 5.0, 3.0, 3.5}}, // Phrygian
        {{6.0, 2.8, 4.5, 3.8, 5.2, 3.0, 3.5}}, // Lydian
        {{6.0, 2.5, 4.5, 3.0, 5.2, 3.2, 4.0}}, // Mixolydian
        {{6.0, 2.8, 4.0, 3.0, 5.2, 3.8, 3.5}}, // Aeolian
        {{6.0, 3.8, 2.8, 4.0, 5.0, 3.2, 3.5}}  // Locrian
    }};
    constexpr std::array<std::array<std::size_t, 7>, 7> modeIntervals = {{
        {{0, 2, 4, 5, 7, 9, 11}},  // Ionian
        {{0, 2, 3, 5, 7, 9, 10}},  // Dorian
        {{0, 1, 3, 5, 7, 8, 10}},  // Phrygian
        {{0, 2, 4, 6, 7, 9, 11}},  // Lydian
        {{0, 2, 4, 5, 7, 9, 10}},  // Mixolydian
        {{0, 2, 3, 5, 7, 8, 10}},  // Aeolian
        {{0, 1, 3, 5, 6, 8, 10}}   // Locrian
    }};

    double profileMean = 0.0;
    for (const float value : profile.normalizedEnergy) {
        if (!std::isfinite(value) || value < 0.0f) {
            error = "Scale estimation requires finite, non-negative chroma energies.";
            return false;
        }
        profileMean += value;
    }
    profileMean /= 12.0;
    if (profileMean <= 1.0e-12 || profile.analyzedFrameCount == 0) {
        error = "Scale estimation requires a non-empty chroma profile.";
        return false;
    }

    std::array<double, 12> centeredProfile{};
    double profileVariance = 0.0;
    for (std::size_t pitch = 0; pitch < 12; ++pitch) {
        centeredProfile[pitch] = static_cast<double>(profile.normalizedEnergy[pitch]) - profileMean;
        profileVariance += centeredProfile[pitch] * centeredProfile[pitch];
    }
    if (profileVariance <= 1.0e-18) {
        error = "Scale estimation cannot distinguish a uniform pitch-class profile.";
        return false;
    }

    struct Candidate {
        std::size_t tonic = 0;
        DiatonicMode mode = DiatonicMode::Ionian;
        double correlation = -2.0;
    };
    Candidate best;
    double secondBest = -2.0;
    const double profileNorm = std::sqrt(profileVariance);

    for (std::size_t tonic = 0; tonic < 12; ++tonic) {
        for (std::size_t mode = 0; mode < modeIntervals.size(); ++mode) {
            std::array<double, 12> tonalTemplate{};
            for (std::size_t degree = 0; degree < 7; ++degree)
                tonalTemplate[(tonic + modeIntervals[mode][degree]) % 12] =
                    modeWeights[mode][degree];

            double templateMean = 0.0;
            for (const double value : tonalTemplate)
                templateMean += value;
            templateMean /= 12.0;

            double covariance = 0.0;
            double templateVariance = 0.0;
            for (std::size_t pitch = 0; pitch < 12; ++pitch) {
                const double centeredTemplate = tonalTemplate[pitch] - templateMean;
                covariance += centeredProfile[pitch] * centeredTemplate;
                templateVariance += centeredTemplate * centeredTemplate;
            }
            const double correlation = covariance /
                (profileNorm * std::sqrt(templateVariance));
            if (correlation > best.correlation) {
                secondBest = best.correlation;
                best = Candidate{tonic, static_cast<DiatonicMode>(mode), correlation};
            } else if (correlation > secondBest) {
                secondBest = correlation;
            }
        }
    }

    ScaleEstimate candidate;
    candidate.tonicPitchClass = best.tonic;
    candidate.mode = best.mode;
    candidate.confidence = static_cast<float>(
        std::clamp((best.correlation + 1.0) * 0.5, 0.0, 1.0));
    candidate.runnerUpMargin = static_cast<float>(
        std::clamp(best.correlation - secondBest, 0.0, 1.0));
    destination = candidate;
    error.clear();
    return true;
}


bool estimateChord(const PitchClassProfile& profile,
                   ChordEstimate& destination,
                   std::string& error) {
    constexpr std::array<std::array<std::size_t, 3>, 6> intervals = {{
        {{0, 4, 7}},  // Major
        {{0, 3, 7}},  // Minor
        {{0, 3, 6}},  // Diminished
        {{0, 4, 8}},  // Augmented
        {{0, 2, 7}},  // Suspended second
        {{0, 5, 7}}   // Suspended fourth
    }};

    double mean = 0.0;
    for (const float value : profile.normalizedEnergy) {
        if (!std::isfinite(value) || value < 0.0f) {
            error = "Chord estimation requires finite, non-negative chroma energies.";
            return false;
        }
        mean += value;
    }
    mean /= 12.0;
    if (mean <= 1.0e-12 || profile.analyzedFrameCount == 0) {
        error = "Chord estimation requires a non-empty chroma profile.";
        return false;
    }

    std::array<double, 12> centered{};
    double profileVariance = 0.0;
    for (std::size_t pitch = 0; pitch < 12; ++pitch) {
        centered[pitch] = static_cast<double>(profile.normalizedEnergy[pitch]) - mean;
        profileVariance += centered[pitch] * centered[pitch];
    }
    if (profileVariance <= 1.0e-18) {
        error = "Chord estimation cannot distinguish a uniform pitch-class profile.";
        return false;
    }

    struct Candidate {
        std::size_t root = 0;
        ChordQuality quality = ChordQuality::Major;
        double correlation = -2.0;
    };
    Candidate best;
    double secondBest = -2.0;
    const double profileNorm = std::sqrt(profileVariance);

    for (std::size_t root = 0; root < 12; ++root) {
        for (std::size_t quality = 0; quality < intervals.size(); ++quality) {
            // Chroma contains relative pitch-class energy, so a binary template
            // cannot distinguish symmetric augmented chords or sus-chord inversions.
            // Encode the expected root/third(or suspension)/fifth energy hierarchy
            // to preserve root evidence when the root is the strongest chord tone.
            constexpr std::array<double, 3> toneWeights = {{0.50, 0.30, 0.20}};
            std::array<double, 12> chordTemplate{};
            for (std::size_t tone = 0; tone < intervals[quality].size(); ++tone)
                chordTemplate[(root + intervals[quality][tone]) % 12] = toneWeights[tone];

            double templateMean = 0.0;
            for (const double value : chordTemplate)
                templateMean += value;
            templateMean /= 12.0;

            double covariance = 0.0;
            double templateVariance = 0.0;
            for (std::size_t pitch = 0; pitch < 12; ++pitch) {
                const double centeredTemplate = chordTemplate[pitch] - templateMean;
                covariance += centered[pitch] * centeredTemplate;
                templateVariance += centeredTemplate * centeredTemplate;
            }
            const double correlation = covariance /
                (profileNorm * std::sqrt(templateVariance));
            if (correlation > best.correlation) {
                secondBest = best.correlation;
                best = Candidate{root, static_cast<ChordQuality>(quality), correlation};
            } else if (correlation > secondBest) {
                secondBest = correlation;
            }
        }
    }

    ChordEstimate candidate;
    candidate.rootPitchClass = best.root;
    candidate.quality = best.quality;
    candidate.confidence = static_cast<float>(
        std::clamp((best.correlation + 1.0) * 0.5, 0.0, 1.0));
    candidate.runnerUpMargin = static_cast<float>(
        std::clamp(best.correlation - secondBest, 0.0, 1.0));
    destination = candidate;
    error.clear();
    return true;
}


bool transcribeChords(const MonoAnalysisBuffer& source,
                      std::size_t windowSizeSamples,
                      std::size_t hopSizeSamples,
                      std::vector<ChordEvent>& destination,
                      std::string& error) {
    if (!std::isfinite(source.sampleRate) || source.sampleRate < 4000.0 ||
        source.sampleRate > 768000.0) {
        error = "Chord transcription requires a sample rate between 4000 and 768000 Hz.";
        return false;
    }
    if (windowSizeSamples < 4096 || hopSizeSamples == 0 ||
        hopSizeSamples > windowSizeSamples) {
        error = "Chord transcription requires a window of at least 4096 samples and a hop between 1 and the window size.";
        return false;
    }
    if (source.samples.size() < windowSizeSamples) {
        error = "Chord transcription input is shorter than one complete analysis window.";
        return false;
    }
    for (const float sample : source.samples) {
        if (!std::isfinite(sample)) {
            error = "Chord transcription input contains a non-finite sample.";
            return false;
        }
    }

    std::vector<ChordEvent> candidate;
    const std::size_t windowCount =
        1 + (source.samples.size() - windowSizeSamples) / hopSizeSamples;
    const double clipDuration = static_cast<double>(source.samples.size()) /
                                source.sampleRate;
    for (std::size_t windowIndex = 0; windowIndex < windowCount; ++windowIndex) {
        const std::size_t start = windowIndex * hopSizeSamples;
        MonoAnalysisBuffer window;
        window.sampleRate = source.sampleRate;
        window.samples.assign(source.samples.begin() + static_cast<std::ptrdiff_t>(start),
                               source.samples.begin() + static_cast<std::ptrdiff_t>(
                                   start + windowSizeSamples));

        PitchClassProfile profile;
        std::string analysisError;
        if (!analyzePitchClassProfile(window, profile, analysisError))
            continue;

        ChordEstimate chord;
        if (!estimateChord(profile, chord, analysisError))
            continue;

        const double windowCenter = static_cast<double>(start) +
                                    static_cast<double>(windowSizeSamples) * 0.5;
        const double halfHop = static_cast<double>(hopSizeSamples) * 0.5;
        const double startSeconds = windowIndex == 0
            ? 0.0
            : (windowCenter - halfHop) / source.sampleRate;
        // Do not extend the final event through a trailing fragment that
        // was too short to form another complete analysis window.
        const double endSeconds = windowIndex + 1 == windowCount
            ? static_cast<double>(start + windowSizeSamples) / source.sampleRate
            : (windowCenter + halfHop) / source.sampleRate;

        if (!candidate.empty() &&
            candidate.back().rootPitchClass == chord.rootPitchClass &&
            candidate.back().quality == chord.quality &&
            startSeconds <= candidate.back().endTimeSeconds + 1.0e-9) {
            auto& event = candidate.back();
            const double previousWeight = static_cast<double>(event.analyzedWindowCount);
            event.confidence = static_cast<float>(
                (event.confidence * previousWeight + chord.confidence) /
                (previousWeight + 1.0));
            event.runnerUpMargin = static_cast<float>(
                (event.runnerUpMargin * previousWeight + chord.runnerUpMargin) /
                (previousWeight + 1.0));
            event.endTimeSeconds = std::max(event.endTimeSeconds, endSeconds);
            ++event.analyzedWindowCount;
        } else {
            candidate.push_back(ChordEvent{
                startSeconds, endSeconds, chord.rootPitchClass, chord.quality,
                chord.confidence, chord.runnerUpMargin, 1
            });
        }
    }

    if (candidate.empty()) {
        error = "Chord transcription found no sufficiently strong tonal windows.";
        return false;
    }
    destination = std::move(candidate);
    error.clear();
    return true;
}


bool estimateBassPitch(const MonoAnalysisBuffer& source,
                       BassPitchEstimate& destination,
                       std::string& error) {
    constexpr std::size_t minimumWindowSize = 4096;
    constexpr std::size_t maximumWindowSize = 32768;
    constexpr int firstMidiNote = 28;
    constexpr int lastMidiNote = 55;
    constexpr double pi = 3.14159265358979323846;

    if (!std::isfinite(source.sampleRate) || source.sampleRate < 4000.0 ||
        source.sampleRate > 768000.0) {
        error = "Bass-pitch analysis requires a sample rate between 4000 and 768000 Hz.";
        return false;
    }

    // Keep a sufficiently long time window for low-frequency discrimination
    // as sample rates rise, while bounding the offline analysis cost.
    const auto targetWindowSize = static_cast<std::size_t>(
        std::llround(source.sampleRate * 0.5));
    const std::size_t desiredWindowSize = std::clamp(
        targetWindowSize, minimumWindowSize, maximumWindowSize);
    // Use the longest available input when a clip is shorter than the ideal
    // sample-rate-adaptive window. This preserves useful analysis for short
    // excerpts while still rejecting inputs too short for bass resolution.
    if (source.samples.size() < minimumWindowSize) {
        error = "Bass-pitch analysis input is shorter than the minimum analysis window.";
        return false;
    }
    const std::size_t windowSize = std::min(desiredWindowSize, source.samples.size());
    const std::size_t hopSize = std::max<std::size_t>(1, windowSize / 2);
    for (const float sample : source.samples) {
        if (!std::isfinite(sample)) {
            error = "Bass-pitch analysis input contains a non-finite sample.";
            return false;
        }
    }

    const std::size_t frameCount = 1 + (source.samples.size() - windowSize) / hopSize;
    constexpr std::size_t noteCount = lastMidiNote - firstMidiNote + 1;
    constexpr std::size_t harmonicCount = 4;
    constexpr std::array<double, harmonicCount> harmonicWeights{1.0, 0.95, 0.3333333333, 0.25};
    std::array<double, noteCount> noteEnergy{};
    std::array<double, noteCount> fundamentalEnergy{};
    std::array<std::size_t, noteCount> winningFrameCounts{};
    std::array<std::array<double, harmonicCount>, noteCount> coefficients{};
    std::array<std::array<bool, harmonicCount>, noteCount> validHarmonics{};
    std::vector<double> windowedFrame(windowSize, 0.0);

    for (int midiNote = firstMidiNote; midiNote <= lastMidiNote; ++midiNote) {
        const auto noteIndex = static_cast<std::size_t>(midiNote - firstMidiNote);
        const double fundamental = 440.0 * std::pow(2.0, (midiNote - 69) / 12.0);
        for (std::size_t harmonic = 0; harmonic < harmonicCount; ++harmonic) {
            const double frequency = fundamental * static_cast<double>(harmonic + 1);
            if (frequency >= source.sampleRate * 0.5)
                continue;
            coefficients[noteIndex][harmonic] = 2.0 * std::cos(
                2.0 * pi * frequency / source.sampleRate);
            validHarmonics[noteIndex][harmonic] = true;
        }
    }
    double totalWindowEnergy = 0.0;

    for (std::size_t frame = 0; frame < frameCount; ++frame) {
        std::array<double, noteCount> frameNoteEnergy{};
        const std::size_t start = frame * hopSize;
        double windowEnergy = 0.0;
        double frameMean = 0.0;
        for (std::size_t i = 0; i < windowSize; ++i)
            frameMean += static_cast<double>(source.samples[start + i]);
        frameMean /= static_cast<double>(windowSize);
        for (std::size_t i = 0; i < windowSize; ++i) {
            const double hann = 0.5 - 0.5 * std::cos(
                2.0 * pi * static_cast<double>(i) / static_cast<double>(windowSize - 1));
            const double sample = (static_cast<double>(source.samples[start + i]) -
                                   frameMean) * hann;
            windowedFrame[i] = sample;
            windowEnergy += sample * sample;
        }
        if (windowEnergy <= 1.0e-18)
            continue;


        for (std::size_t noteIndex = 0; noteIndex < noteCount; ++noteIndex) {
            if (!validHarmonics[noteIndex][0])
                continue;
            for (std::size_t harmonic = 0; harmonic < harmonicCount; ++harmonic) {
                if (!validHarmonics[noteIndex][harmonic])
                    continue;
                const double coefficient = coefficients[noteIndex][harmonic];
                double previous = 0.0;
                double previous2 = 0.0;
                for (std::size_t i = 0; i < windowSize; ++i) {
                    const double current = windowedFrame[i] + coefficient * previous - previous2;
                    previous2 = previous;
                    previous = current;
                }
                const double power = std::max(0.0, previous * previous +
                    previous2 * previous2 - coefficient * previous * previous2);
                if (harmonic == 0)
                    fundamentalEnergy[noteIndex] += power;
                frameNoteEnergy[noteIndex] += power * harmonicWeights[harmonic];
            }
            noteEnergy[noteIndex] += frameNoteEnergy[noteIndex];
        }
        const auto frameWinner = static_cast<std::size_t>(
            std::distance(frameNoteEnergy.begin(),
                std::max_element(frameNoteEnergy.begin(), frameNoteEnergy.end())));
        if (frameNoteEnergy[frameWinner] > 1.0e-12)
            ++winningFrameCounts[frameWinner];
        totalWindowEnergy += windowEnergy;
    }

    std::size_t bestIndex = 0;
    double bestEnergy = 0.0;
    double secondEnergy = 0.0;
    for (std::size_t i = 0; i < noteEnergy.size(); ++i) {
        if (noteEnergy[i] > bestEnergy) {
            secondEnergy = bestEnergy;
            bestEnergy = noteEnergy[i];
            bestIndex = i;
        } else if (noteEnergy[i] > secondEnergy) {
            secondEnergy = noteEnergy[i];
        }
    }
    const double normalizedBassEvidence = bestEnergy /
        (static_cast<double>(windowSize) * totalWindowEnergy);
    if (!std::isfinite(bestEnergy) || bestEnergy <= 1.0e-12 ||
        totalWindowEnergy <= 1.0e-12 || normalizedBassEvidence < 0.002) {
        error = "Bass-pitch analysis found no sufficiently strong energy in the supported bass register.";
        return false;
    }

    BassPitchEstimate candidate;
    candidate.midiNote = firstMidiNote + static_cast<int>(bestIndex);
    candidate.frequencyHz = 440.0 * std::pow(2.0, (candidate.midiNote - 69) / 12.0);
    candidate.stableFrameRatio = static_cast<float>(winningFrameCounts[bestIndex]) /
                                 static_cast<float>(frameCount);
    double secondFundamentalEnergy = 0.0;
    for (std::size_t i = 0; i < fundamentalEnergy.size(); ++i) {
        if (i != bestIndex)
            secondFundamentalEnergy = std::max(secondFundamentalEnergy, fundamentalEnergy[i]);
    }
    // Harmonic support can make a sub-octave candidate score nearly as high as
    // a pure tone's fundamental. Confidence therefore compares fundamentals,
    // while the pitch decision itself still uses the harmonic-aware score.
    const double bestFundamentalEnergy = fundamentalEnergy[bestIndex];
    const float energySeparation = static_cast<float>(bestFundamentalEnergy > 1.0e-12
        ? std::clamp((bestFundamentalEnergy - secondFundamentalEnergy) /
                     bestFundamentalEnergy, 0.0, 1.0)
        : 0.0);
    candidate.confidence = energySeparation * candidate.stableFrameRatio;
    candidate.analyzedFrameCount = frameCount;
    destination = candidate;
    error.clear();
    return true;
}


bool transcribeBassNotes(const MonoAnalysisBuffer& source,
                         std::size_t windowSizeSamples,
                         std::size_t hopSizeSamples,
                         std::vector<BassNoteEvent>& destination,
                         std::string& error) {
    if (!std::isfinite(source.sampleRate) || source.sampleRate < 4000.0 ||
        source.sampleRate > 768000.0) {
        error = "Bass transcription requires a sample rate between 4000 and 768000 Hz.";
        return false;
    }
    if (windowSizeSamples < 4096 || hopSizeSamples == 0 ||
        hopSizeSamples > windowSizeSamples) {
        error = "Bass transcription requires a window of at least 4096 samples and a hop between 1 and the window size.";
        return false;
    }
    if (source.samples.size() < windowSizeSamples) {
        error = "Bass transcription input is shorter than one complete analysis window.";
        return false;
    }
    for (const float sample : source.samples) {
        if (!std::isfinite(sample)) {
            error = "Bass transcription input contains a non-finite sample.";
            return false;
        }
    }

    std::vector<BassNoteEvent> candidate;
    BassPitchEstimate pitch;
    std::string pitchError;
    const std::size_t windowCount =
        1 + (source.samples.size() - windowSizeSamples) / hopSizeSamples;
    const double clipDuration = static_cast<double>(source.samples.size()) /
                                source.sampleRate;
    for (std::size_t windowIndex = 0; windowIndex < windowCount; ++windowIndex) {
        const std::size_t start = windowIndex * hopSizeSamples;
        MonoAnalysisBuffer window;
        window.sampleRate = source.sampleRate;
        window.samples.assign(source.samples.begin() + static_cast<std::ptrdiff_t>(start),
                               source.samples.begin() + static_cast<std::ptrdiff_t>(
                                   start + windowSizeSamples));
        if (!estimateBassPitch(window, pitch, pitchError))
            continue;

        // Assign each overlapping analysis window to its hop-sized time region.
        // Extend the first and final regions to the exact audio clip boundaries.
        const double windowCenter = static_cast<double>(start) +
                                    static_cast<double>(windowSizeSamples) * 0.5;
        const double halfHop = static_cast<double>(hopSizeSamples) * 0.5;
        const double startSeconds = windowIndex == 0
            ? 0.0
            : (windowCenter - halfHop) / source.sampleRate;
        const double endSeconds = windowIndex + 1 == windowCount
            ? clipDuration
            : (windowCenter + halfHop) / source.sampleRate;
        if (!candidate.empty() && candidate.back().midiNote == pitch.midiNote &&
            startSeconds <= candidate.back().endTimeSeconds + 1.0e-9) {
            auto& event = candidate.back();
            const double previousWeight = static_cast<double>(event.analyzedWindowCount);
            event.confidence = static_cast<float>(
                (event.confidence * previousWeight + pitch.confidence) /
                (previousWeight + 1.0));
            event.endTimeSeconds = std::max(event.endTimeSeconds, endSeconds);
            ++event.analyzedWindowCount;
        } else {
            candidate.push_back(BassNoteEvent{
                startSeconds, endSeconds, pitch.midiNote, pitch.confidence, 1
            });
        }
    }

    if (candidate.empty()) {
        error = "Bass transcription found no sufficiently strong notes in the supported bass register.";
        return false;
    }
    destination = std::move(candidate);
    error.clear();
    return true;
}

} // namespace kubilay::analysis
