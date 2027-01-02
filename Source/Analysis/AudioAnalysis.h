#pragma once

#include <array>
#include <cstddef>
#include <string>
#include <vector>

namespace kubilay::analysis {

struct MonoAnalysisBuffer {
    std::vector<float> samples;
    double sampleRate = 0.0;
    std::size_t sourceChannelCount = 0;
};

// Prepares offline analysis audio. Near-cancelling multichannel fold-downs use
// the strongest source channel so anti-phase material remains analyzable.
bool prepareMonoAnalysisBuffer(const float* const* channelData,
                               std::size_t channelCount,
                               std::size_t frameCount,
                               double sampleRate,
                               MonoAnalysisBuffer& destination,
                               std::string& error);


struct AnalysisFrame {
    std::size_t startSample = 0;
    double startTimeSeconds = 0.0;
    float rms = 0.0f;
    float peak = 0.0f;
    float zeroCrossingRate = 0.0f;
};

// Produces complete, overlapping analysis windows. The destination is only
// replaced after every frame has been validated and calculated successfully.
bool buildAnalysisFrames(const MonoAnalysisBuffer& source,
                         std::size_t windowSize,
                         std::size_t hopSize,
                         std::vector<AnalysisFrame>& destination,
                         std::string& error);


struct OnsetEvent {
    std::size_t frameIndex = 0;
    std::size_t startSample = 0;
    double timeSeconds = 0.0;
    float strength = 0.0f;
};

// Detects positive frame-to-frame RMS rises using an adaptive mean/stddev
// threshold. Adjacent candidates are reduced to local maxima.
bool detectOnsets(const std::vector<AnalysisFrame>& frames,
                  float thresholdMultiplier,
                  std::size_t minSeparationFrames,
                  std::vector<OnsetEvent>& destination,
                  std::string& error);


struct TempoEstimate {
    double bpm = 0.0;
    float confidence = 0.0f;
    std::size_t intervalCount = 0;
};

// Estimates tempo from onset intervals. Candidate beat multiples are tested
// explicitly so missed beats do not automatically halve the detected tempo.
bool estimateTempo(const std::vector<OnsetEvent>& onsets,
                   double minimumBpm,
                   double maximumBpm,
                   TempoEstimate& destination,
                   std::string& error);


struct BeatGrid {
    double bpm = 0.0;
    double phaseSeconds = 0.0;
    float confidence = 0.0f;
    std::vector<double> beatTimesSeconds;
};

// Fits a stable beat phase to detected onsets and returns beat positions
// spanning the observed onset range. Weak attacks contribute less to phase.
bool estimateBeatGrid(const std::vector<OnsetEvent>& onsets,
                      const TempoEstimate& tempo,
                      BeatGrid& destination,
                      std::string& error);


struct BarGrid {
    std::size_t beatsPerBar = 4;
    std::size_t downbeatBeatIndex = 0;
    float confidence = 0.0f;
    std::vector<double> barStartTimesSeconds;
};

// Estimates the metrical downbeat phase for a caller-supplied meter (2-12 beats per bar)
// from onset accents on an existing beat grid; supports simple and compound groupings.
bool estimateBarGrid(const std::vector<OnsetEvent>& onsets,
                     const BeatGrid& beatGrid,
                     std::size_t beatsPerBar,
                     BarGrid& destination,
                     std::string& error);


struct PitchClassProfile {
    // C, C#, D, D#, E, F, F#, G, G#, A, A#, B; values sum to one.
    std::array<float, 12> normalizedEnergy{};
    std::size_t analyzedFrameCount = 0;
};

// Builds a fundamental-frequency chroma profile using windowed Goertzel
// analysis over MIDI notes 36-84. This is tonal evidence, not a key decision.
bool analyzePitchClassProfile(const MonoAnalysisBuffer& source,
                              PitchClassProfile& destination,
                              std::string& error);


struct KeyEstimate {
    // C=0, C#=1, ... B=11.
    std::size_t tonicPitchClass = 0;
    bool isMinor = false;
    float confidence = 0.0f;
    float runnerUpMargin = 0.0f;
};

// Compares a normalized chroma profile against rotated major/minor tonal
// templates. Confidence is the best Pearson correlation mapped to [0,1];
// runnerUpMargin reports separation from the second-best key candidate.
bool estimateMusicalKey(const PitchClassProfile& profile,
                        KeyEstimate& destination,
                        std::string& error);

enum class DiatonicMode {
    Ionian = 0,
    Dorian,
    Phrygian,
    Lydian,
    Mixolydian,
    Aeolian,
    Locrian
};

struct ScaleEstimate {
    std::size_t tonicPitchClass = 0;
    DiatonicMode mode = DiatonicMode::Ionian;
    float confidence = 0.0f;
    float runnerUpMargin = 0.0f;
};

// Compares chroma evidence against all 84 tonic/mode combinations.
bool estimateDiatonicScale(const PitchClassProfile& profile,
                           ScaleEstimate& destination,
                           std::string& error);


enum class ChordQuality {
    Major = 0,
    Minor,
    Diminished,
    Augmented,
    Suspended2,
    Suspended4
};

struct ChordEstimate {
    // C=0, C#=1, ... B=11.
    std::size_t rootPitchClass = 0;
    ChordQuality quality = ChordQuality::Major;
    float confidence = 0.0f;
    float runnerUpMargin = 0.0f;
};

// Estimates a single triad-like chord from normalized chroma evidence.
bool estimateChord(const PitchClassProfile& profile,
                   ChordEstimate& destination,
                   std::string& error);


struct ChordEvent {
    double startTimeSeconds = 0.0;
    double endTimeSeconds = 0.0;
    std::size_t rootPitchClass = 0;
    ChordQuality quality = ChordQuality::Major;
    float confidence = 0.0f;
    float runnerUpMargin = 0.0f;
    std::size_t analyzedWindowCount = 0;
};

// Produces a time-ordered chord progression from overlapping chroma windows.
// Adjacent windows with the same root and quality are merged into one event.
bool transcribeChords(const MonoAnalysisBuffer& source,
                      std::size_t windowSizeSamples,
                      std::size_t hopSizeSamples,
                      std::vector<ChordEvent>& destination,
                      std::string& error);


struct BassPitchEstimate {
    // MIDI note number in the supported bass register (28-55).
    int midiNote = 0;
    double frequencyHz = 0.0;
    float confidence = 0.0f;
    // Fraction of analyzed frames whose strongest bass candidate matches midiNote.
    float stableFrameRatio = 0.0f;
    std::size_t analyzedFrameCount = 0;
};

// Estimates the strongest fundamental candidate in the bass register using
// overlapping Hann-windowed Goertzel measurements. This is a bass-note
// estimate, not a polyphonic transcription.
bool estimateBassPitch(const MonoAnalysisBuffer& source,
                       BassPitchEstimate& destination,
                       std::string& error);


struct BassNoteEvent {
    double startTimeSeconds = 0.0;
    double endTimeSeconds = 0.0;
    int midiNote = 0;
    float confidence = 0.0f;
    std::size_t analyzedWindowCount = 0;
};

// Produces a time-ordered bass-note timeline from fixed analysis windows.
// Consecutive windows with the same MIDI note are merged into one event.
bool transcribeBassNotes(const MonoAnalysisBuffer& source,
                         std::size_t windowSizeSamples,
                         std::size_t hopSizeSamples,
                         std::vector<BassNoteEvent>& destination,
                         std::string& error);

} // namespace kubilay::analysis
