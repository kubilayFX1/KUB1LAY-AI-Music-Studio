#include <juce_gui_extra/juce_gui_extra.h>
#include <juce_audio_utils/juce_audio_utils.h>
#include <limits>
#include "../Core/ProjectModel.h"
#include "../Core/ProjectJson.h"
#include "../IO/MidiFileIO.h"
#include "../IO/WavFileIO.h"
#include "../IO/AudioFileIO.h"
#include "../IO/ProjectAssetIO.h"
#include "../Audio/SampleLibrary.h"
#include "../Audio/AudioPlaybackBuffer.h"
#include "../Audio/AudioEngine.h"

using namespace juce;
namespace core = kubilay::core;

namespace
{
class StudioWorkspace final : public AudioAppComponent, private Timer
{
public:
    StudioWorkspace()
    {
        project.id = "kub1lay-session";
        project.name = "Untitled Session";
        project.tempoBpm = 100.0;

        addAndMakeVisible(arrangementButton);
        addAndMakeVisible(pianoRollButton);
        addAndMakeVisible(addTrackButton);
        addAndMakeVisible(addNoteButton);
        addAndMakeVisible(saveButton);
        addAndMakeVisible(openButton);
        addAndMakeVisible(importMidiButton);
        addAndMakeVisible(exportMidiButton);
        addAndMakeVisible(exportWavButton);
        addAndMakeVisible(importReferenceButton);
        addAndMakeVisible(playButton);
        addAndMakeVisible(stopButton);
        addAndMakeVisible(scanSamplesButton);
        addAndMakeVisible(statusLabel);
        addAndMakeVisible(trackSelector);
        addAndMakeVisible(tempoSlider);
        addAndMakeVisible(tempoLabel);
        addAndMakeVisible(muteTrackButton);
        addAndMakeVisible(soloTrackButton);
        addAndMakeVisible(gainSlider);
        addAndMakeVisible(panSlider);
        addAndMakeVisible(outputBusLabel);
        addAndMakeVisible(outputBusSelector);
        addAndMakeVisible(addBusButton);
        addAndMakeVisible(masterGainLabel);
        addAndMakeVisible(masterGainSlider);
        addAndMakeVisible(resetMeterButton);

        arrangementButton.setButtonText("ARRANGEMENT");
        pianoRollButton.setButtonText("PIANO ROLL");
        addTrackButton.setButtonText("+ TRACK");
        addNoteButton.setButtonText("+ NOTE");
        saveButton.setButtonText("SAVE");
        openButton.setButtonText("OPEN");
        importMidiButton.setButtonText("IMPORT MIDI");
        exportMidiButton.setButtonText("EXPORT MIDI");
        exportWavButton.setButtonText("EXPORT WAV");
        importReferenceButton.setButtonText("IMPORT AUDIO");
        playButton.setButtonText("PLAY");
        stopButton.setButtonText("STOP");
        scanSamplesButton.setButtonText("SCAN SAMPLES");
        addBusButton.setButtonText("+ BUS");
        resetMeterButton.setButtonText("RESET METER");
        resetMeterButton.onClick = [this] {
            playbackBuffer.resetPeakHoldAndClipping();
            showStatus("Master peak hold and clip indicator reset.");
            repaint();
        };
        masterGainLabel.setText("MASTER", dontSendNotification);
        masterGainLabel.setColour(Label::textColourId, Colour(0xffaab0ca));
        masterGainLabel.setFont(FontOptions(10.0f, Font::bold));
        masterGainSlider.setRange(-60.0, 12.0, 0.1);
        masterGainSlider.setValue(project.masterGainDb, dontSendNotification);
        masterGainSlider.setTextBoxStyle(Slider::TextBoxLeft, false, 48, 22);
        masterGainSlider.setNumDecimalPlacesToDisplay(1);
        masterGainSlider.setTextValueSuffix(" dB");
        masterGainSlider.onValueChange = [this] {
            project.masterGainDb = (float)masterGainSlider.getValue();
        };
        outputBusLabel.setText("OUTPUT", dontSendNotification);
        outputBusLabel.setColour(Label::textColourId, Colour(0xffaab0ca));
        outputBusLabel.setFont(FontOptions(10.0f, Font::bold));
        outputBusSelector.setTextWhenNothingSelected("Master");
        outputBusSelector.onChange = [this]
        {
            if (!hasSelectedTrack()) return;
            const int itemId = outputBusSelector.getSelectedId();
            std::string route;
            if (itemId > 1) {
                const int busIndex = itemId - 2;
                if (busIndex >= 0 && busIndex < (int)project.tracks.size() &&
                    project.tracks[(size_t)busIndex].type == core::TrackType::Bus &&
                    busIndex != selectedTrackIndex)
                    route = project.tracks[(size_t)busIndex].id;
            }
            project.tracks[(size_t)selectedTrackIndex].outputBusId = route;
            showStatus(route.empty() ? "Selected track routed to Master."
                                     : "Selected track output routed to Bus.");
        };
        muteTrackButton.setButtonText("MUTE");
        soloTrackButton.setButtonText("SOLO");
        muteTrackButton.setClickingTogglesState(true);
        soloTrackButton.setClickingTogglesState(true);
        gainSlider.setRange(-60.0, 12.0, 0.1);
        gainSlider.setTextBoxStyle(Slider::TextBoxLeft, false, 54, 22);
        gainSlider.setNumDecimalPlacesToDisplay(1);
        gainSlider.setTextValueSuffix(" dB");
        panSlider.setRange(-1.0, 1.0, 0.01);
        panSlider.setTextBoxStyle(Slider::TextBoxLeft, false, 42, 22);
        panSlider.setNumDecimalPlacesToDisplay(2);
        muteTrackButton.onClick = [this] {
            if (!hasSelectedTrack()) return;
            project.tracks[(size_t)selectedTrackIndex].muted = muteTrackButton.getToggleState();
            showStatus(muteTrackButton.getToggleState() ? "Selected track muted." : "Selected track unmuted.");
        };
        soloTrackButton.onClick = [this] {
            if (!hasSelectedTrack()) return;
            project.tracks[(size_t)selectedTrackIndex].solo = soloTrackButton.getToggleState();
            showStatus(soloTrackButton.getToggleState() ? "Selected track soloed." : "Selected track solo disabled.");
        };
        gainSlider.onValueChange = [this] {
            if (hasSelectedTrack()) project.tracks[(size_t)selectedTrackIndex].gainDb = (float)gainSlider.getValue();
        };
        panSlider.onValueChange = [this] {
            if (hasSelectedTrack()) project.tracks[(size_t)selectedTrackIndex].pan = (float)panSlider.getValue();
        };
        statusLabel.setText("Ready", dontSendNotification);
        statusLabel.setColour(Label::textColourId, Colour(0xff858ba8));
        statusLabel.setFont(FontOptions(11.0f));
        trackSelector.setTextWhenNothingSelected("Select track");
        trackSelector.onChange = [this]
        {
            selectedTrackIndex = jlimit(0, jmax(0, (int)project.tracks.size() - 1),
                                         trackSelector.getSelectedId() - 1);
            selectedNoteIndex = -1;
            refreshMixerControls();
            repaint();
        };
        refreshTrackSelector();

        arrangementButton.onClick = [this] { pianoMode = false; updateButtons(); repaint(); };
        pianoRollButton.onClick = [this] { pianoMode = true; updateButtons(); repaint(); };
        addTrackButton.onClick = [this] { addTrack(); };
        addBusButton.onClick = [this] { addBus(); };
        addNoteButton.onClick = [this] { addNote(); };
        saveButton.onClick = [this] { chooseSaveProject(); };
        openButton.onClick = [this] { chooseOpenProject(); };
        importMidiButton.onClick = [this] { chooseImportMidi(); };
        exportMidiButton.onClick = [this] { chooseExportMidi(); };
        exportWavButton.onClick = [this] { chooseExportWav(); };
        importReferenceButton.onClick = [this] { chooseImportReference(); };
        playButton.onClick = [this] { playReferenceAudio(); };
        stopButton.onClick = [this] { playbackBuffer.stop(); showStatus("Playback stopped."); repaint(); };
        scanSamplesButton.onClick = [this] { chooseSampleFolder(); };

        tempoSlider.setRange(50.0, 200.0, 1.0);
        tempoSlider.setValue(project.tempoBpm);
        tempoSlider.setTextBoxStyle(Slider::TextBoxRight, false, 58, 24);
        tempoSlider.onValueChange = [this]
        {
            project.tempoBpm = tempoSlider.getValue();
            tempoLabel.setText("BPM", dontSendNotification);
        };

        addTrackWithName("MELODY", core::TrackType::Instrument);
        addTrackWithName("DRUMS", core::TrackType::Drums);
        addTrackWithName("BASS", core::TrackType::Bass);
        addTrackWithName("808", core::TrackType::Bass);
        updateButtons();
        setSize(1180, 720);
        setAudioChannels(0, 2);
        startTimerHz(30);
    }

    ~StudioWorkspace() override
    {
        shutdownAudio();
    }

    void prepareToPlay(int, double sampleRate) override
    {
        if (std::isfinite(sampleRate) && sampleRate > 0.0)
            deviceSampleRate.store(sampleRate, std::memory_order_release);
    }

    void getNextAudioBlock(const AudioSourceChannelInfo& bufferToFill) override
    {
        if (bufferToFill.buffer == nullptr)
            return;

        playbackBuffer.process(*bufferToFill.buffer,
                               bufferToFill.startSample,
                               bufferToFill.numSamples);
    }

    void releaseResources() override {}

    void timerCallback() override { repaint(); }

    void paint(Graphics& g) override
    {
        g.fillAll(Colour(0xff0d101b));
        g.setColour(Colour(0xff171c2b));
        g.fillRoundedRectangle(getLocalBounds().toFloat().reduced(14.0f), 14.0f);

        g.setColour(Colour(0xfff2efff));
        g.setFont(FontOptions(25.0f, Font::bold));
        g.drawText("KUB1LAY", 32, 22, 190, 34, Justification::left);
        g.setColour(Colour(0xff858ba8));
        g.setFont(FontOptions(11.0f, Font::bold));
        g.drawText("AI MUSIC STUDIO  /  WORKSPACE", 34, 55, 300, 18, Justification::left);

        g.setColour(Colour(0xff252b40));
        g.drawHorizontalLine(92, 28.0f, (float)getWidth() - 28.0f);

        const float masterPeak = playbackBuffer.getPeakLevel();
        const float masterRms = playbackBuffer.getRmsLevel();
        const float masterRmsHold = playbackBuffer.getRmsHoldLevel();
        const float masterPeakHold = playbackBuffer.getPeakHoldLevel();
        const bool masterClipping = playbackBuffer.hasClipped();
        const float leftPeak = playbackBuffer.getChannelPeakLevel(0);
        const float rightPeak = playbackBuffer.getChannelPeakLevel(1);
        const float leftPeakHold = playbackBuffer.getChannelPeakHoldLevel(0);
        const float rightPeakHold = playbackBuffer.getChannelPeakHoldLevel(1);
        const float leftRms = playbackBuffer.getChannelRmsLevel(0);
        const float rightRms = playbackBuffer.getChannelRmsLevel(1);
        const float leftRmsHold = playbackBuffer.getChannelRmsHoldLevel(0);
        const float rightRmsHold = playbackBuffer.getChannelRmsHoldLevel(1);
        const float stereoBalance = playbackBuffer.getStereoBalance();
        const float stereoCorrelation = playbackBuffer.getStereoCorrelation();
        const float monoCompatibilityRms = playbackBuffer.getMonoCompatibilityRms();
        const float stereoWidth = playbackBuffer.getStereoWidth();
        const float stereoMidRms = playbackBuffer.getStereoMidRms();
        const float stereoSideRms = playbackBuffer.getStereoSideRms();
        const bool leftClipping = playbackBuffer.hasChannelClipped(0);
        const bool rightClipping = playbackBuffer.hasChannelClipped(1);
        const float meterWidth = 180.0f;
        const float meterX = (float)getWidth() - 218.0f;
        const float leftMeterY = 173.0f;
        const float rightMeterY = 182.0f;

        // Numeric labels make the calibrated meter marks readable at a glance.
        // Label every calibrated reference tick while keeping the close high-end
        // labels narrow enough to avoid collisions on the 180 px meter.
        constexpr float meterLabelDbValues[] = {
            -60.0f, -48.0f, -36.0f, -24.0f, -18.0f, -12.0f, -6.0f, 0.0f
        };
        g.setColour(Colour(0xff858ba8));
        g.setFont(FontOptions(6.5f, Font::bold));
        for (const float markDb : meterLabelDbValues) {
            const float markX = meterX + meterWidth * ((markDb + 60.0f) / 60.0f);
            const String label = markDb == 0.0f ? "0" : String((int)markDb);
            g.drawText(label, (int)std::round(markX) - 9, 151, 18, 10,
                       Justification::centred);
        }
        g.setColour(Colour(0xffaab0ca));
        g.setFont(FontOptions(9.0f, Font::bold));
        const auto toMeterDb = [](float level)
        {
            return level > 0.000001f ? Decibels::gainToDecibels(level) : -120.0f;
        };
        const float peakDb = toMeterDb(masterPeak);
        const float peakHoldDb = toMeterDb(masterPeakHold);
        const float masterRmsDb = toMeterDb(masterRms);
        const float masterRmsHoldDb = toMeterDb(masterRmsHold);
        const float leftPeakDb = toMeterDb(leftPeak);
        const float rightPeakDb = toMeterDb(rightPeak);
        const float leftPeakHoldDb = toMeterDb(leftPeakHold);
        const float rightPeakHoldDb = toMeterDb(rightPeakHold);
        const float leftRmsDb = toMeterDb(leftRms);
        const float rightRmsDb = toMeterDb(rightRms);
        const float leftRmsHoldDb = toMeterDb(leftRmsHold);
        const float rightRmsHoldDb = toMeterDb(rightRmsHold);
        const String meterReadout = "M PK/H " + String(peakDb, 1) + "/" +
            String(peakHoldDb, 1) + " RMS/H " + String(masterRmsDb, 1) + "/" +
            String(masterRmsHoldDb, 1) + "  L PK/H " + String(leftPeakDb, 1) + "/" +
            String(leftPeakHoldDb, 1) + " R PK/H " + String(rightPeakDb, 1) + "/" +
            String(rightPeakHoldDb, 1) + "  RMS/H " +
            String(leftRmsDb, 1) + "/" + String(leftRmsHoldDb, 1) + "  " +
            String(rightRmsDb, 1) + "/" + String(rightRmsHoldDb, 1) + " dB BAL " +
            (std::abs(stereoBalance) < 0.02f
                ? String("C")
                : (stereoBalance < 0.0f
                    ? String("L ") + String((int)std::round(-stereoBalance * 100.0f)) + "%"
                    : String("R ") + String((int)std::round(stereoBalance * 100.0f)) + "%")) + " CORR " + String(stereoCorrelation, 2) + " MONO " + String(toMeterDb(monoCompatibilityRms), 1) + " dB WIDTH " + String((int)std::round(stereoWidth * 100.0f)) + "% M/S " +
            String(toMeterDb(stereoMidRms), 1) + "/" + String(toMeterDb(stereoSideRms), 1) + " dB";
        g.setFont(FontOptions(6.5f, Font::bold));
        g.drawText(meterReadout, (int)meterX - 805, 168, 800, 16, Justification::right);
        if (masterClipping) {
            g.setColour(Colour(0xffe05265));
            g.drawText("CLIP", (int)meterX + 128, 168, 48, 16, Justification::right);
        }
        g.setColour(Colour(0xff56bde8));
        g.setFont(FontOptions(8.0f, Font::bold));
        g.drawText("RMS", (int)meterX - 38, 168, 22, 10, Justification::centredRight);
        const auto drawChannelMeter = [&g, meterX, meterWidth](const char* label, float y,
                                                              float peak, float rms, float peakHold,
                                                              float rmsHold)
        {
            g.setColour(Colour(0xffaab0ca));
            g.setFont(FontOptions(8.0f, Font::bold));
            g.drawText(label, (int)meterX - 14, (int)y - 2, 10, 10, Justification::centredLeft);
            const auto levelToMeterPosition = [](float level)
            {
                if (!std::isfinite(level) || level <= 0.001f)
                    return 0.0f;
                const float db = Decibels::gainToDecibels(level, -60.0f);
                return jlimit(0.0f, 1.0f, (db + 60.0f) / 60.0f);
            };
            g.setColour(Colour(0xff252b40));
            g.fillRoundedRectangle(meterX, y, meterWidth, 6.0f, 2.0f);
            // Calibrated reference marks: -60, -48, -36, -24, -18, -12, -6 and 0 dB.
            constexpr float meterDbMarks[] = {-60.0f, -48.0f, -36.0f, -24.0f, -18.0f, -12.0f, -6.0f, 0.0f};
            for (const float markDb : meterDbMarks) {
                const float markX = meterX + meterWidth * ((markDb + 60.0f) / 60.0f);
                g.setColour(Colour(0xff59617b));
                g.drawVerticalLine((int)std::round(markX), y - 1.0f, y + 7.0f);
            }
            const float fill = levelToMeterPosition(peak);
            // Use graduated level zones: green below -18 dB, yellow to -6 dB,
            // orange up to 0 dB, and a red end-stop when the signal clips.
            constexpr float greenLimit = 0.70f;  // -18 dB on the -60..0 dB scale.
            constexpr float yellowLimit = 0.90f; // -6 dB on the -60..0 dB scale.
            const float greenFill = jmin(fill, greenLimit);
            const float yellowFill = jlimit(0.0f, yellowLimit - greenLimit, fill - greenLimit);
            const float orangeFill = jlimit(0.0f, 1.0f - yellowLimit, fill - yellowLimit);
            if (greenFill > 0.0f) {
                g.setColour(Colour(0xff55c99a));
                g.fillRoundedRectangle(meterX, y, meterWidth * greenFill, 6.0f, 2.0f);
            }
            if (yellowFill > 0.0f) {
                g.setColour(Colour(0xffe6c65c));
                g.fillRect(meterX + meterWidth * greenLimit, y,
                           meterWidth * yellowFill, 6.0f);
            }
            if (orangeFill > 0.0f) {
                g.setColour(Colour(0xffe88b45));
                g.fillRect(meterX + meterWidth * yellowLimit, y,
                           meterWidth * orangeFill, 6.0f);
            }
            if (peak >= 1.0f) {
                g.setColour(Colour(0xffe05265));
                g.fillRect(meterX + meterWidth - 2.0f, y - 1.0f, 2.0f, 8.0f);
            }
            const float rmsX = meterX + meterWidth * levelToMeterPosition(rms);
            g.setColour(Colour(0xff56bde8));
            g.drawLine(rmsX, y - 1.0f, rmsX, y + 7.0f, 1.5f);
            if (peakHold > 0.0f) {
                const float holdX = meterX + meterWidth * levelToMeterPosition(peakHold);
                g.setColour(Colour(0xfff2efff));
                g.drawLine(holdX, y - 1.0f, holdX, y + 7.0f, 1.5f);
            }
            if (rmsHold > 0.0f) {
                const float rmsHoldX = meterX + meterWidth * levelToMeterPosition(rmsHold);
                g.setColour(Colour(0xffb58cff));
                g.drawLine(rmsHoldX, y, rmsHoldX, y + 6.0f, 1.0f);
            }
        };
        drawChannelMeter("L", leftMeterY, leftPeak, leftRms, leftPeakHold, leftRmsHold);
        drawChannelMeter("R", rightMeterY, rightPeak, rightRms, rightPeakHold, rightRmsHold);
        if (leftClipping || rightClipping) {
            g.setColour(Colour(0xffe05265));
            g.setFont(FontOptions(8.0f, Font::bold));
            if (leftClipping)
                g.drawText("CLIP", (int)meterX + 184, (int)leftMeterY - 2, 32, 10, Justification::left);
            if (rightClipping)
                g.drawText("CLIP", (int)meterX + 184, (int)rightMeterY - 2, 32, 10, Justification::left);
        }

        g.setColour(Colour(0xffaab0ca));
        g.setFont(FontOptions(12.0f, Font::bold));
        g.drawText(pianoMode ? "PIANO ROLL" : "ARRANGEMENT", 30, 126, 250, 22, Justification::left);

        const int left = 190;
        const int top = 190;
        const int rowHeight = pianoMode ? 28 : 76;
        const int gridWidth = getWidth() - left - 34;
        const int columns = pianoMode ? 32 : 16;
        const float cellWidth = (float)gridWidth / (float)columns;

        if (pianoMode)
        {
            for (int row = 0; row < 12; ++row)
            {
                const int y = top + row * rowHeight;
                g.setColour(row % 2 == 0 ? Colour(0xff1d2334) : Colour(0xff20263a));
                g.fillRect(left, y, gridWidth, rowHeight);
                g.setColour(Colour(0xff343b54));
                g.drawHorizontalLine(y, (float)left, (float)(left + gridWidth));
                g.setColour(Colour(0xffaab0ca));
                g.setFont(10.0f);
                g.drawText("C" + String(5 - row / 12), 34, y, 120, rowHeight, Justification::centredLeft);
            }
        }
        else
        {
            for (int row = 0; row < (int)project.tracks.size(); ++row)
            {
                const int y = top + row * rowHeight;
                g.setColour(row % 2 == 0 ? Colour(0xff1d2334) : Colour(0xff20263a));
                g.fillRoundedRectangle((float)left, (float)y, (float)gridWidth, (float)(rowHeight - 8), 6.0f);
                g.setColour(Colour(0xffc7c9dc));
                g.setFont(FontOptions(13.0f, Font::bold));
                g.drawText(project.tracks[(size_t)row].name, 34, y, 140, rowHeight - 8, Justification::centredLeft);
                g.setColour(Colour(0xff343b54));
                for (int beat = 0; beat <= columns; ++beat)
                    g.drawVerticalLine(left + (int)(beat * cellWidth), (float)y, (float)(y + rowHeight - 8));
                for (const auto& clip : project.tracks[(size_t)row].clips)
                {
                    const float x = (float)left + (float)clip.startTick / (float)project.ppq * cellWidth * 4.0f;
                    const float w = (float)clip.lengthTicks / (float)project.ppq * cellWidth * 4.0f;
                    const bool isAudioTrack = project.tracks[(size_t)row].type == core::TrackType::Audio;
                    g.setColour(isAudioTrack ? Colour(0xff203b49) : Colour(0xff7856c9));
                    g.fillRoundedRectangle(x + 2.0f, (float)y + 8.0f, jmax(8.0f, w - 4.0f), (float)rowHeight - 24.0f, 5.0f);
                    if (isAudioTrack && !referenceWaveform.empty() && w > 16.0f)
                    {
                        const float waveformLeft = x + 7.0f;
                        const float waveformWidth = jmax(1.0f, w - 14.0f);
                        const float waveformCentre = (float)y + 43.0f;
                        const float waveformHalfHeight = 15.0f;
                        const auto pointCount = referenceWaveform.size();
                        g.setColour(Colour(0xff62d6c5));
                        for (size_t point = 0; point < pointCount; ++point)
                        {
                            const auto& envelope = referenceWaveform[point];
                            const float px = waveformLeft + (pointCount > 1
                                ? (float)point * waveformWidth / (float)(pointCount - 1) : waveformWidth * 0.5f);
                            const float maximum = jlimit(-1.0f, 1.0f, envelope.maximum);
                            const float minimum = jlimit(-1.0f, 1.0f, envelope.minimum);
                            g.drawLine(px, waveformCentre - maximum * waveformHalfHeight,
                                       px, waveformCentre - minimum * waveformHalfHeight, 1.0f);
                        }
                    }
                    g.setColour(Colours::white);
                    g.setFont(11.0f);
                    g.drawText(clip.name, (int)x + 8, y + 8, jmax(10, (int)w - 12), 16, Justification::centredLeft);
                }
            }
        }

        if (!pianoMode && playbackBuffer.getPositionInSamples() > 0) {
            const double seconds = (double)playbackBuffer.getPositionInSamples() /
                                   jmax(1.0, deviceSampleRate.load(std::memory_order_acquire));
            const double ticks = seconds * project.tempoBpm / 60.0 * (double)project.ppq;
            const float playheadX = (float)left + (float)(ticks / (double)project.ppq) * cellWidth;
            g.setColour(Colour(0xffffc66d));
            g.drawLine(playheadX, (float)top, playheadX,
                       (float)(top + (int)project.tracks.size() * rowHeight - 8), 2.0f);
        }

        if (pianoMode && selectedTrackIndex >= 0 && selectedTrackIndex < (int)project.tracks.size())
        {
            const auto& track = project.tracks[(size_t)selectedTrackIndex];
            if (!track.clips.empty())
            {
                const auto& notes = track.clips.front().notes;
                for (int i = 0; i < (int)notes.size(); ++i)
                {
                    const auto& note = notes[(size_t)i];
                    const int y = top + (11 - (int)note.noteNumber % 12) * rowHeight;
                    const float x = (float)left + (float)note.startTick / (float)project.ppq * cellWidth;
                    const float w = jmax(7.0f, (float)note.lengthTicks / (float)project.ppq * cellWidth);
                    g.setColour(i == selectedNoteIndex ? Colour(0xffe4d8ff) : Colour(0xff9a76f5));
                    g.fillRoundedRectangle(x + 1.0f, (float)y + 3.0f, w - 2.0f, (float)rowHeight - 6.0f, 4.0f);
                    if (i == selectedNoteIndex)
                    {
                        g.setColour(Colour(0xfff2efff));
                        g.drawRoundedRectangle(x + 1.0f, (float)y + 3.0f, w - 2.0f, (float)rowHeight - 6.0f, 4.0f, 1.5f);
                    }
                }

                const int velocityTop = top + 12 * rowHeight + 18;
                g.setColour(Colour(0xffaab0ca));
                g.setFont(FontOptions(11.0f, Font::bold));
                g.drawText("VELOCITY", left, velocityTop, 90, 16, Justification::left);
                g.setColour(Colour(0xff343b54));
                g.drawHorizontalLine(velocityTop + 58, (float)left, (float)(left + gridWidth));
                for (int i = 0; i < (int)notes.size(); ++i)
                {
                    const auto& note = notes[(size_t)i];
                    const float x = (float)left + (float)note.startTick / (float)project.ppq * cellWidth;
                    const float barHeight = (float)note.velocity * 0.48f;
                    g.setColour(i == selectedNoteIndex ? Colour(0xffe4d8ff) : Colour(0xff7655c7));
                    g.fillRoundedRectangle(x + 2.0f, (float)(velocityTop + 58) - barHeight,
                                           9.0f, barHeight, 2.0f);
                }
            }
        }

        g.setColour(Colour(0xff777e9d));
        g.setFont(11.0f);
        g.drawText(pianoMode ? "Click the grid to add a note. Select a track before editing." :
                   "Track lanes and clips are shown here. Add a track or switch to Piano Roll.",
                   30, getHeight() - 38, getWidth() - 60, 20, Justification::left);
    }

    void resized() override
    {
        arrangementButton.setBounds(30, 78, 130, 34);
        pianoRollButton.setBounds(168, 78, 112, 34);
        addBusButton.setBounds(getWidth() - 410, 78, 88, 34);
        addTrackButton.setBounds(getWidth() - 310, 78, 92, 34);
        addNoteButton.setBounds(getWidth() - 210, 78, 82, 34);
        saveButton.setBounds(30, 116, 72, 28);
        openButton.setBounds(108, 116, 72, 28);
        importMidiButton.setBounds(186, 116, 104, 28);
        exportMidiButton.setBounds(296, 116, 104, 28);
        exportWavButton.setBounds(406, 116, 96, 28);
        importReferenceButton.setBounds(510, 116, 112, 28);
        playButton.setBounds(628, 116, 62, 28);
        stopButton.setBounds(696, 116, 62, 28);
        trackSelector.setBounds(770, 116, 150, 28);
        statusLabel.setBounds(930, 116, getWidth() - 960, 28);
        trackSelector.setVisible(pianoMode);
        muteTrackButton.setBounds(190, 142, 62, 24);
        soloTrackButton.setBounds(258, 142, 62, 24);
        gainSlider.setBounds(330, 142, 190, 24);
        panSlider.setBounds(530, 142, 150, 24);
        outputBusLabel.setBounds(690, 142, 52, 24);
        outputBusSelector.setBounds(744, 142, 190, 24);
        masterGainLabel.setBounds(942, 142, 58, 24);
        masterGainSlider.setBounds(998, 142, 158, 24);
        resetMeterButton.setBounds(getWidth() - 100, 188, 82, 22);
        tempoLabel.setBounds(getWidth() - 430, 29, 42, 24);
        tempoSlider.setBounds(getWidth() - 390, 24, 190, 30);
    }

    void mouseDown(const MouseEvent& event) override
    {
        if (!pianoMode || selectedTrackIndex < 0 || selectedTrackIndex >= (int)project.tracks.size())
            return;

        constexpr int left = 190;
        constexpr int top = 170;
        constexpr int rowHeight = 28;
        const int gridWidth = jmax(1, getWidth() - left - 34);
        if (event.x < left || event.x >= left + gridWidth || event.y < top)
            return;

        auto& track = project.tracks[(size_t)selectedTrackIndex];
        ensureClip(track);
        auto& clip = track.clips.front();
        const float cellWidth = (float)gridWidth / 32.0f;
        const int velocityTop = top + 12 * rowHeight + 18;

        if (event.y >= velocityTop && event.y <= velocityTop + 60)
        {
            int nearest = -1;
            int nearestDistance = 14;
            for (int i = 0; i < (int)clip.notes.size(); ++i)
            {
                const int noteX = left + (int)((double)clip.notes[(size_t)i].startTick /
                                               (double)project.ppq * cellWidth);
                const int distance = std::abs(event.x - noteX);
                if (distance < nearestDistance) { nearest = i; nearestDistance = distance; }
            }
            if (nearest >= 0)
            {
                selectedNoteIndex = nearest;
                dragMode = DragMode::Velocity;
                updateVelocityFromY(clip.notes[(size_t)nearest], event.y, velocityTop);
                repaint();
            }
            return;
        }

        const int noteRow = (event.y - top) / rowHeight;
        if (noteRow < 0 || noteRow >= 12)
            return;

        selectedNoteIndex = -1;
        for (int i = (int)clip.notes.size() - 1; i >= 0; --i)
        {
            const auto& note = clip.notes[(size_t)i];
            const int noteY = top + (11 - (int)note.noteNumber % 12) * rowHeight;
            const float noteX = (float)left + (float)note.startTick / (float)project.ppq * cellWidth;
            const float noteW = jmax(7.0f, (float)note.lengthTicks / (float)project.ppq * cellWidth);
            if (event.x >= noteX && event.x <= noteX + noteW &&
                event.y >= noteY && event.y <= noteY + rowHeight)
            {
                selectedNoteIndex = i;
                dragStartX = event.x;
                dragStartY = event.y;
                originalNote = note;
                dragMode = event.x >= noteX + noteW - 9.0f ? DragMode::Resize : DragMode::Move;
                repaint();
                return;
            }
        }

        const int tick = ((event.x - left) * (int)project.ppq * 4) / gridWidth;
        const int pitch = jlimit(48, 84, 72 - noteRow);
        clip.notes.push_back(core::Note{tick, (std::int64_t)project.ppq / 2,
                                        (std::uint8_t)pitch, 100, 1});
        selectedNoteIndex = (int)clip.notes.size() - 1;
        dragStartX = event.x;
        dragStartY = event.y;
        originalNote = clip.notes.back();
        dragMode = DragMode::Move;
        clip.lengthTicks = jmax(clip.lengthTicks, (std::int64_t)tick + (std::int64_t)project.ppq / 2);
        repaint();
    }

    void mouseDrag(const MouseEvent& event) override
    {
        if (dragMode == DragMode::None || selectedTrackIndex < 0 ||
            selectedTrackIndex >= (int)project.tracks.size())
            return;
        auto& track = project.tracks[(size_t)selectedTrackIndex];
        if (track.clips.empty() || selectedNoteIndex < 0 ||
            selectedNoteIndex >= (int)track.clips.front().notes.size())
            return;

        auto& note = track.clips.front().notes[(size_t)selectedNoteIndex];
        constexpr int left = 190;
        constexpr int top = 170;
        constexpr int rowHeight = 28;
        const int gridWidth = jmax(1, getWidth() - left - 34);
        const double ticksPerPixel = (double)project.ppq * 4.0 / (double)gridWidth;
        const auto snap = [this](std::int64_t ticks)
        {
            const std::int64_t step = jmax(1, (int)project.ppq / 4);
            return (ticks / step) * step;
        };

        if (dragMode == DragMode::Velocity)
        {
            updateVelocityFromY(note, event.y, top + 12 * rowHeight + 18);
        }
        else if (dragMode == DragMode::Move)
        {
            const auto delta = (std::int64_t)std::llround((event.x - dragStartX) * ticksPerPixel);
            note.startTick = jmax((std::int64_t)0, snap(originalNote.startTick + delta));
            const int rowDelta = (event.y - dragStartY) / rowHeight;
            note.noteNumber = (std::uint8_t)jlimit(0, 127, (int)originalNote.noteNumber - rowDelta);
        }
        else if (dragMode == DragMode::Resize)
        {
            const auto delta = (std::int64_t)std::llround((event.x - dragStartX) * ticksPerPixel);
            note.lengthTicks = jmax((std::int64_t)project.ppq / 16,
                                    snap(jmax((std::int64_t)project.ppq / 16,
                                              originalNote.lengthTicks + delta)));
        }
        auto& clip = track.clips.front();
        clip.lengthTicks = jmax(clip.lengthTicks, note.startTick + note.lengthTicks);
        repaint();
    }

    void mouseUp(const MouseEvent&) override { dragMode = DragMode::None; }

private:
    void showStatus(const String& message)
    {
        statusLabel.setText(message, dontSendNotification);
    }

    void reportError(const String& message)
    {
        showStatus("Error: " + message);
        AlertWindow::showMessageBoxAsync(MessageBoxIconType::WarningIcon,
            "KUB1LAY AI Music Studio", message);
    }

    void chooseSaveProject()
    {
        chooser = std::make_unique<FileChooser>("Save KUB1LAY project",
            File::getSpecialLocation(File::userDocumentsDirectory).getChildFile("Untitled.kub1lay"), "*.kub1lay");
        chooser->launchAsync(FileBrowserComponent::saveMode | FileBrowserComponent::canSelectFiles,
            [this](const FileChooser& fc)
            {
                auto file = fc.getResult();
                if (file == File{}) return;
                if (!file.hasFileExtension("kub1lay")) file = file.withFileExtension(".kub1lay");
                auto candidate = project;
                std::string assetError;
                if (!kubilay::audio::copyProjectAssets(candidate,
                        currentProjectFile.getParentDirectory(), file.getParentDirectory(), assetError)) {
                    reportError("Project assets could not be copied: " + String(assetError));
                    return;
                }
                if (referenceFile.existsAsFile()) {
                    std::string importedAssetId;
                    if (!kubilay::audio::importAudioReferenceIntoProject(
                            referenceFile, file.getParentDirectory(), candidate,
                            importedAssetId, assetError)) {
                        reportError("Reference audio could not be stored in the project: " + String(assetError));
                        return;
                    }
                    if (!kubilay::audio::addAudioReferenceClipToProject(
                            candidate, importedAssetId,
                            referenceFile.getFileNameWithoutExtension().toStdString(),
                            referenceInfo.durationSeconds, assetError)) {
                        reportError("Reference audio could not be added to the Arrangement: " + String(assetError));
                        return;
                    }
                }
                if (!file.replaceWithText(core::projectToJson(candidate))) {
                    reportError("Project file could not be written.");
                    return;
                }
                project = std::move(candidate);
                currentProjectFile = file;
                showStatus("Saved project and audio assets: " + file.getFileName());
            });
    }

    void chooseOpenProject()
    {
        chooser = std::make_unique<FileChooser>("Open KUB1LAY project",
            File::getSpecialLocation(File::userDocumentsDirectory), "*.kub1lay;*.json");
        chooser->launchAsync(FileBrowserComponent::openMode | FileBrowserComponent::canSelectFiles,
            [this](const FileChooser& fc)
            {
                const auto file = fc.getResult();
                if (file == File{}) return;
                core::Project candidate;
                std::string error;
                if (!core::projectFromJson(file.loadFileAsString(), candidate, error))
                { reportError("Could not open project: " + String(error)); return; }
                AudioBuffer<float> restoredReferenceAudio;
                File restoredReferenceFile;
                kubilay::audio::AudioFileInfo restoredReferenceInfo;
                std::vector<kubilay::audio::AudioWaveformPoint> restoredReferenceWaveform;
                const core::Clip* referenceClip = nullptr;
                for (const auto& track : candidate.tracks) {
                    if (track.type != core::TrackType::Audio) continue;
                    const auto clip = std::find_if(track.clips.begin(), track.clips.end(),
                        [](const core::Clip& item) { return !item.sourceAssetId.empty(); });
                    if (clip != track.clips.end()) { referenceClip = &*clip; break; }
                }
                if (referenceClip != nullptr) {
                    File assetFile;
                    if (!kubilay::audio::resolveProjectAudioAsset(
                            file.getParentDirectory(), candidate, referenceClip->sourceAssetId,
                            assetFile, error)) {
                        reportError("Could not restore project reference audio: " + String(error));
                        return;
                    }
                    if (!kubilay::audio::decodeAudioFile(
                            assetFile, restoredReferenceAudio, restoredReferenceInfo, error)) {
                        reportError("Could not decode project reference audio: " + String(error));
                        return;
                    }
                    if (!kubilay::audio::buildAudioWaveform(
                            restoredReferenceAudio, 1600, restoredReferenceWaveform, error)) {
                        reportError("Could not build project reference waveform: " + String(error));
                        return;
                    }
                    restoredReferenceFile = assetFile;
                }

                project = std::move(candidate);
                currentProjectFile = file;
                referenceAudio = std::move(restoredReferenceAudio);
                referenceFile = restoredReferenceFile;
                referenceInfo = restoredReferenceInfo;
                referenceWaveform = std::move(restoredReferenceWaveform);
                selectedTrackIndex = 0;
                selectedNoteIndex = -1;
                refreshTrackSelector();
                tempoSlider.setValue(project.tempoBpm, dontSendNotification);
                masterGainSlider.setValue(project.masterGainDb, dontSendNotification);
                showStatus(referenceFile.existsAsFile()
                    ? "Opened project and restored audio: " + file.getFileName()
                    : "Opened: " + file.getFileName());
                repaint();
            });
    }

    void chooseImportMidi()
    {
        chooser = std::make_unique<FileChooser>("Import MIDI file",
            File::getSpecialLocation(File::userDocumentsDirectory), "*.mid;*.midi");
        chooser->launchAsync(FileBrowserComponent::openMode | FileBrowserComponent::canSelectFiles,
            [this](const FileChooser& fc)
            {
                const auto file = fc.getResult();
                if (file == File{}) return;
                MemoryBlock bytes;
                if (!file.loadFileAsData(bytes)) { reportError("MIDI file could not be read."); return; }
                core::Project candidate;
                std::string error;
                if (!core::importMidiFile(bytes.getData(), bytes.getSize(), candidate, error))
                { reportError("MIDI import failed: " + String(error)); return; }
                project = std::move(candidate);
                selectedTrackIndex = 0;
                selectedNoteIndex = -1;
                refreshTrackSelector();
                tempoSlider.setValue(project.tempoBpm, dontSendNotification);
                masterGainSlider.setValue(project.masterGainDb, dontSendNotification);
                showStatus("Imported MIDI: " + file.getFileName());
                repaint();
            });
    }

    void playReferenceAudio()
    {
        const double outputRate = deviceSampleRate.load(std::memory_order_acquire);
        if (!std::isfinite(outputRate) || outputRate < 8000.0 || outputRate > 384000.0) {
            reportError("The audio device has not reported a supported sample rate.");
            return;
        }
        playbackBuffer.stop();
        showStatus("Rendering full Arrangement...");
        importJobs.addJob(new ArrangementRenderJob(this, project, currentProjectFile, outputRate), true);
    }

    class ArrangementRenderJob final : public ThreadPoolJob
    {
    public:
        ArrangementRenderJob(StudioWorkspace* owner, core::Project session,
                             File sessionFile, double rate)
            : ThreadPoolJob("Render Arrangement"), workspace(owner),
              project(std::move(session)), projectFile(std::move(sessionFile)), sampleRate(rate) {}

        JobStatus runJob() override
        {
            AudioBuffer<float> rendered;
            std::string error;
            const auto assetDirectory = projectFile.existsAsFile()
                ? projectFile.getParentDirectory() : File::getCurrentWorkingDirectory();
            const bool success = kubilay::audio::renderProject(
                project, sampleRate, assetDirectory, rendered, error);
            MessageManager::callAsync([safe = workspace, audio = std::move(rendered),
                                      rate = sampleRate, message = std::move(error), success]() mutable
            {
                if (safe == nullptr) return;
                if (!success) {
                    safe->reportError("Arrangement render failed: " + String(message));
                    return;
                }

                // The callback must be stopped before replacing its playback buffer.
                safe->shutdownAudio();
                if (!safe->playbackBuffer.prepare(audio)) {
                    safe->setAudioChannels(0, 2);
                    safe->reportError("The rendered Arrangement could not be prepared for playback.");
                    return;
                }
                safe->setAudioChannels(0, 2);
                safe->playbackBuffer.start();
                safe->showStatus("Playing full Arrangement | " + String(rate, 0) + " Hz");
                safe->repaint();
            });
            return jobHasFinished;
        }

    private:
        Component::SafePointer<StudioWorkspace> workspace;
        core::Project project;
        File projectFile;
        double sampleRate = 44100.0;
    };

    void chooseImportReference()
    {
        chooser = std::make_unique<FileChooser>("Import audio reference (WAV / MP3)",
            File::getSpecialLocation(File::userMusicDirectory), "*.wav;*.mp3");
        chooser->launchAsync(FileBrowserComponent::openMode | FileBrowserComponent::canSelectFiles,
            [this](const FileChooser& fc)
            {
                const auto file = fc.getResult();
                if (file == File{}) return;
                showStatus("Decoding reference audio...");
                importJobs.addJob(new AudioImportJob(this, file), true);
            });
    }

    class AudioImportJob final : public ThreadPoolJob
    {
    public:
        AudioImportJob(StudioWorkspace* owner, File source)
            : ThreadPoolJob("Decode reference audio"), workspace(owner), file(std::move(source)) {}

        JobStatus runJob() override
        {
            kubilay::audio::AudioFileInfo metadata;
            AudioBuffer<float> decoded;
            std::string error;
            const bool decodedSuccessfully =
                kubilay::audio::decodeAudioFile(file, decoded, metadata, error);
            kubilay::audio::AudioSignalMetrics metrics;
            const bool analyzedSuccessfully = decodedSuccessfully &&
                kubilay::audio::analyzeAudioBuffer(decoded, metrics, error);
            std::vector<kubilay::audio::AudioWaveformPoint> waveform;
            const bool waveformBuilt = decodedSuccessfully && analyzedSuccessfully &&
                kubilay::audio::buildAudioWaveform(decoded, 1600, waveform, error);
            const bool success = decodedSuccessfully && analyzedSuccessfully && waveformBuilt;
            MessageManager::callAsync([safe = workspace, source = file, data = std::move(decoded),
                                      info = std::move(metadata), signal = metrics,
                                      envelope = std::move(waveform),
                                      message = std::move(error), success]() mutable
            {
                if (safe == nullptr) return;
                if (!success)
                {
                    safe->reportError("Audio import failed: " + String(message));
                    return;
                }
                safe->referenceAudio = std::move(data);
                safe->referenceFile = source;
                safe->referenceInfo = info;
                safe->referenceWaveform = std::move(envelope);
                safe->repaint();
                const auto duration = String(info.durationSeconds, 2);
                safe->showStatus("Reference loaded: " + source.getFileName() + " | " +
                    String(info.sampleRate, 0) + " Hz | " + String(info.channelCount) +
                    " ch | " + duration + " s | Peak " + String(signal.peakAmplitude, 3) +
                    " | RMS " + String(signal.rmsAmplitude, 3));
                AlertWindow::showMessageBoxAsync(MessageBoxIconType::InfoIcon,
                    "Reference audio imported",
                    "File: " + source.getFileName() + "\nFormat: " + String(info.format) +
                    "\nSample rate: " + String(info.sampleRate, 0) + " Hz" +
                    "\nChannels: " + String(info.channelCount) +
                    "\nDuration: " + duration + " seconds" +
                    "\nPeak: " + String(signal.peakAmplitude, 3) +
                    "\nRMS: " + String(signal.rmsAmplitude, 3) +
                    "\nClipped samples: " + String(signal.clippedSampleRatio * 100.0, 2) + "%" +
                    "\nDecoded and analyzed in a background worker.");
            });
            return jobHasFinished;
        }
    private:
        Component::SafePointer<StudioWorkspace> workspace;
        File file;
    };

    void chooseExportMidi()
    {
        chooser = std::make_unique<FileChooser>("Export MIDI file",
            File::getSpecialLocation(File::userDocumentsDirectory).getChildFile("KUB1LAY.mid"), "*.mid");
        chooser->launchAsync(FileBrowserComponent::saveMode | FileBrowserComponent::canSelectFiles,
            [this](const FileChooser& fc)
            {
                auto file = fc.getResult();
                if (file == File{}) return;
                if (!file.hasFileExtension("mid")) file = file.withFileExtension(".mid");
                MemoryBlock bytes;
                std::string error;
                if (!core::exportMidiFile(project, bytes, error))
                { reportError("MIDI export failed: " + String(error)); return; }
                if (!file.replaceWithData(bytes.getData(), bytes.getSize()))
                    reportError("MIDI file could not be written.");
                else showStatus("Exported MIDI: " + file.getFileName());
            });
    }

    void chooseExportWav()
    {
        chooser = std::make_unique<FileChooser>("Export WAV audio",
            File::getSpecialLocation(File::userDocumentsDirectory).getChildFile("KUB1LAY-Mix.wav"), "*.wav");
        chooser->launchAsync(FileBrowserComponent::saveMode | FileBrowserComponent::canSelectFiles,
            [this](const FileChooser& fc)
            {
                auto file = fc.getResult();
                if (file == File{}) return;
                if (!file.hasFileExtension("wav")) file = file.withFileExtension(".wav");
                MemoryBlock bytes;
                std::string error;
                const auto assetDirectory = currentProjectFile.existsAsFile()
                    ? currentProjectFile.getParentDirectory()
                    : File::getCurrentWorkingDirectory();
                if (!kubilay::audio::exportWavFile(project, 44100.0, assetDirectory, bytes, error))
                { reportError("WAV export failed: " + String(error)); return; }
                if (!file.replaceWithData(bytes.getData(), bytes.getSize()))
                    reportError("WAV file could not be written.");
                else showStatus("Exported 24-bit WAV: " + file.getFileName());
            });
    }

    void chooseSampleFolder()
    {
        chooser = std::make_unique<FileChooser>("Choose a folder containing audio samples",
            File::getSpecialLocation(File::userMusicDirectory), String(), true);
        chooser->launchAsync(FileBrowserComponent::openMode | FileBrowserComponent::canSelectDirectories,
            [this](const FileChooser& fc)
            {
                const auto folder = fc.getResult();
                if (folder == File{}) return;
                showStatus("Scanning audio samples...");
                const auto result = kubilay::audio::scanSampleLibrary(folder, 3000);
                if (!result.error.empty())
                {
                    reportError(String(result.error));
                    return;
                }

                sampleCatalog = result.samples;
                String summary = "Found " + String((int)sampleCatalog.size()) +
                                 " readable audio sample(s).";
                if (result.filesExamined >= 3000)
                    summary += "\nScan limit reached (3,000 files).";
                const int previewCount = jmin(8, (int)sampleCatalog.size());
                for (int i = 0; i < previewCount; ++i)
                    summary += "\n- " + String(sampleCatalog[(size_t)i].name) +
                               "  (" + String(sampleCatalog[(size_t)i].durationSeconds, 2) + " s)";
                showStatus("Sample library: " + String((int)sampleCatalog.size()) + " audio files");
                AlertWindow::showMessageBoxAsync(MessageBoxIconType::InfoIcon,
                    "KUB1LAY Sample Library", summary);
            });
    }

    bool hasSelectedTrack() const
    {
        return selectedTrackIndex >= 0 && selectedTrackIndex < (int)project.tracks.size();
    }

    void refreshMixerControls()
    {
        const bool available = hasSelectedTrack();
        muteTrackButton.setEnabled(available);
        soloTrackButton.setEnabled(available);
        gainSlider.setEnabled(available);
        panSlider.setEnabled(available);
        outputBusSelector.setEnabled(available);
        if (!available) {
            outputBusSelector.clear(dontSendNotification);
            outputBusSelector.addItem("Master", 1);
            return;
        }

        const auto& track = project.tracks[(size_t)selectedTrackIndex];
        muteTrackButton.setToggleState(track.muted, dontSendNotification);
        soloTrackButton.setToggleState(track.solo, dontSendNotification);
        gainSlider.setValue(track.gainDb, dontSendNotification);
        panSlider.setValue(track.pan, dontSendNotification);

        outputBusSelector.clear(dontSendNotification);
        outputBusSelector.addItem("Master", 1);
        int selectedRouteId = 1;
        for (int i = 0; i < (int)project.tracks.size(); ++i) {
            const auto& candidate = project.tracks[(size_t)i];
            if (candidate.type != core::TrackType::Bus || i == selectedTrackIndex)
                continue;
            const int itemId = i + 2;
            outputBusSelector.addItem(candidate.name, itemId);
            if (candidate.id == track.outputBusId)
                selectedRouteId = itemId;
        }
        outputBusSelector.setSelectedId(selectedRouteId, dontSendNotification);
    }

    void refreshTrackSelector()
    {
        const int previous = selectedTrackIndex;
        trackSelector.clear(dontSendNotification);
        for (int i = 0; i < (int)project.tracks.size(); ++i)
            trackSelector.addItem(String(project.tracks[(size_t)i].name), i + 1);
        selectedTrackIndex = jlimit(0, jmax(0, (int)project.tracks.size() - 1), previous);
        if (!project.tracks.empty())
            trackSelector.setSelectedId(selectedTrackIndex + 1, dontSendNotification);
        refreshMixerControls();
    }

    void updateVelocityFromY(core::Note& note, int y, int velocityTop)
    {
        const int velocity = jlimit(1, 127, (velocityTop + 58 - y) * 127 / 58);
        note.velocity = (std::uint8_t)velocity;
    }

    void updateButtons()
    {
        trackSelector.setVisible(pianoMode);
        arrangementButton.setColour(TextButton::buttonColourId,
            pianoMode ? Colour(0xff252b40) : Colour(0xff7655c7));
        pianoRollButton.setColour(TextButton::buttonColourId,
            pianoMode ? Colour(0xff7655c7) : Colour(0xff252b40));
    }

    void addTrackWithName(const String& name, core::TrackType type)
    {
        core::Track track;
        track.id = "track-" + String(project.tracks.size() + 1).toStdString();
        track.name = name.toStdString();
        track.type = type;
        project.tracks.push_back(std::move(track));
        refreshTrackSelector();
    }

    void addTrack()
    {
        const int count = (int)project.tracks.size() + 1;
        addTrackWithName("TRACK " + String(count), core::TrackType::Instrument);
        repaint();
    }

    void addBus()
    {
        const int count = 1 + (int)std::count_if(project.tracks.begin(), project.tracks.end(),
            [](const core::Track& track) { return track.type == core::TrackType::Bus; });
        addTrackWithName("BUS " + String(count), core::TrackType::Bus);
        showStatus("Added BUS " + String(count) + ". Select a track and choose its output.");
        repaint();
    }

    void ensureClip(core::Track& track)
    {
        if (!track.clips.empty())
            return;
        core::Clip clip;
        clip.id = "clip-" + String(project.tracks.size()).toStdString();
        clip.name = "MIDI Clip";
        clip.lengthTicks = project.ppq * 4;
        track.clips.push_back(std::move(clip));
    }

    void addNote()
    {
        if (project.tracks.empty())
            return;
        ensureClip(project.tracks.front());
        auto& clip = project.tracks.front().clips.front();
        clip.notes.push_back(core::Note{(std::int64_t)clip.notes.size() * 480, 480, 60, 100, 1});
        clip.lengthTicks = jmax(clip.lengthTicks, (std::int64_t)clip.notes.size() * 480);
        pianoMode = true;
        updateButtons();
        repaint();
    }

    enum class DragMode { None, Move, Resize, Velocity };
    core::Project project;
    bool pianoMode = false;
    int selectedTrackIndex = 0;
    int selectedNoteIndex = -1;
    int dragStartX = 0, dragStartY = 0;
    DragMode dragMode = DragMode::None;
    core::Note originalNote;
    ComboBox trackSelector;
    TextButton arrangementButton, pianoRollButton, addTrackButton, addNoteButton;
    TextButton saveButton, openButton, importMidiButton, exportMidiButton, exportWavButton, importReferenceButton, scanSamplesButton;
    TextButton playButton, stopButton, muteTrackButton, soloTrackButton, addBusButton, resetMeterButton;
    Label outputBusLabel, masterGainLabel;
    ComboBox outputBusSelector;
    Slider gainSlider, panSlider, masterGainSlider;
    ThreadPool importJobs{1};
    AudioBuffer<float> referenceAudio;
    kubilay::audio::AudioPlaybackBuffer playbackBuffer;
    std::atomic<double> deviceSampleRate{44100.0};
    std::vector<kubilay::audio::AudioWaveformPoint> referenceWaveform;
    File referenceFile;
    File currentProjectFile;
    kubilay::audio::AudioFileInfo referenceInfo;
    std::vector<kubilay::audio::SampleAsset> sampleCatalog;
    Slider tempoSlider;
    Label tempoLabel, statusLabel;
    std::unique_ptr<FileChooser> chooser;
};

class StudioWindow final : public DocumentWindow
{
public:
    StudioWindow() : DocumentWindow("KUB1LAY AI Music Studio",
        Colour(0xff0d101b), DocumentWindow::allButtons)
    {
        setUsingNativeTitleBar(true);
        setContentOwned(new StudioWorkspace(), true);
        centreWithSize(1180, 720);
        setResizable(true, true);
        setVisible(true);
    }

    void closeButtonPressed() override
    {
        JUCEApplication::getInstance()->systemRequestedQuit();
    }
};

class StudioApplication final : public JUCEApplication
{
public:
    const String getApplicationName() override { return "KUB1LAY AI Music Studio"; }
    const String getApplicationVersion() override { return "0.2.0"; }
    bool moreThanOneInstanceAllowed() override { return true; }

    void initialise(const String&) override { window = std::make_unique<StudioWindow>(); }
    void shutdown() override { window.reset(); }

private:
    std::unique_ptr<StudioWindow> window;
};
}

START_JUCE_APPLICATION(StudioApplication)
