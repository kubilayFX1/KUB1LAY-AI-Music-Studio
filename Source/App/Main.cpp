#include <juce_gui_extra/juce_gui_extra.h>
#include "../Core/ProjectModel.h"
#include "../Core/ProjectJson.h"
#include "../IO/MidiFileIO.h"

using namespace juce;
namespace core = kubilay::core;

namespace
{
class StudioWorkspace final : public Component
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
        addAndMakeVisible(statusLabel);
        addAndMakeVisible(tempoSlider);
        addAndMakeVisible(tempoLabel);

        arrangementButton.setButtonText("ARRANGEMENT");
        pianoRollButton.setButtonText("PIANO ROLL");
        addTrackButton.setButtonText("+ TRACK");
        addNoteButton.setButtonText("+ NOTE");
        saveButton.setButtonText("SAVE");
        openButton.setButtonText("OPEN");
        importMidiButton.setButtonText("IMPORT MIDI");
        exportMidiButton.setButtonText("EXPORT MIDI");
        statusLabel.setText("Ready", dontSendNotification);
        statusLabel.setColour(Label::textColourId, Colour(0xff858ba8));
        statusLabel.setFont(FontOptions(11.0f));

        arrangementButton.onClick = [this] { pianoMode = false; updateButtons(); repaint(); };
        pianoRollButton.onClick = [this] { pianoMode = true; updateButtons(); repaint(); };
        addTrackButton.onClick = [this] { addTrack(); };
        addNoteButton.onClick = [this] { addNote(); };
        saveButton.onClick = [this] { chooseSaveProject(); };
        openButton.onClick = [this] { chooseOpenProject(); };
        importMidiButton.onClick = [this] { chooseImportMidi(); };
        exportMidiButton.onClick = [this] { chooseExportMidi(); };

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
    }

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

        g.setColour(Colour(0xffaab0ca));
        g.setFont(FontOptions(12.0f, Font::bold));
        g.drawText(pianoMode ? "PIANO ROLL" : "ARRANGEMENT", 30, 126, 250, 22, Justification::left);

        const int left = 190;
        const int top = 170;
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
                    g.setColour(Colour(0xff7856c9));
                    g.fillRoundedRectangle(x + 2.0f, (float)y + 8.0f, jmax(8.0f, w - 4.0f), (float)rowHeight - 24.0f, 5.0f);
                    g.setColour(Colours::white);
                    g.setFont(11.0f);
                    g.drawText(clip.name, (int)x + 8, y + 8, jmax(10, (int)w - 12), rowHeight - 24, Justification::centredLeft);
                }
            }
        }

        if (pianoMode && !project.tracks.empty() && !project.tracks.front().clips.empty())
        {
            const auto& notes = project.tracks.front().clips.front().notes;
            for (const auto& note : notes)
            {
                const int y = top + (11 - (int)note.noteNumber % 12) * rowHeight;
                const float x = (float)left + (float)note.startTick / (float)project.ppq * cellWidth;
                const float w = jmax(5.0f, (float)note.lengthTicks / (float)project.ppq * cellWidth);
                g.setColour(Colour(0xff9a76f5));
                g.fillRoundedRectangle(x + 1.0f, (float)y + 3.0f, w - 2.0f, (float)rowHeight - 6.0f, 4.0f);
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
        addTrackButton.setBounds(getWidth() - 310, 78, 92, 34);
        addNoteButton.setBounds(getWidth() - 210, 78, 82, 34);
        saveButton.setBounds(30, 116, 72, 28);
        openButton.setBounds(108, 116, 72, 28);
        importMidiButton.setBounds(186, 116, 104, 28);
        exportMidiButton.setBounds(296, 116, 104, 28);
        statusLabel.setBounds(412, 116, getWidth() - 442, 28);
        tempoLabel.setBounds(getWidth() - 430, 29, 42, 24);
        tempoSlider.setBounds(getWidth() - 390, 24, 190, 30);
    }

    void mouseDown(const MouseEvent& event) override
    {
        if (!pianoMode || project.tracks.empty())
            return;

        constexpr int left = 190;
        constexpr int top = 170;
        constexpr int rowHeight = 28;
        if (event.x < left || event.y < top)
            return;

        const int noteRow = (event.y - top) / rowHeight;
        const int tick = ((event.x - left) * (int)project.ppq * 4) /
                         jmax(1, getWidth() - left - 34);
        if (noteRow < 0 || noteRow >= 12 || tick < 0)
            return;

        ensureClip(project.tracks.front());
        auto& clip = project.tracks.front().clips.front();
        const int pitch = jlimit(48, 84, 72 - noteRow);
        clip.notes.push_back(core::Note{tick, (std::int64_t)project.ppq / 2,
                                        (std::uint8_t)pitch, 100, 1});
        clip.lengthTicks = jmax(clip.lengthTicks, (std::int64_t)tick + (std::int64_t)project.ppq / 2);
        repaint();
    }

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
                if (!file.replaceWithText(core::projectToJson(project)))
                    reportError("Project file could not be written.");
                else showStatus("Saved: " + file.getFileName());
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
                project = std::move(candidate);
                tempoSlider.setValue(project.tempoBpm, dontSendNotification);
                showStatus("Opened: " + file.getFileName());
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
                tempoSlider.setValue(project.tempoBpm, dontSendNotification);
                showStatus("Imported MIDI: " + file.getFileName());
                repaint();
            });
    }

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

    void updateButtons()
    {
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
    }

    void addTrack()
    {
        const int count = (int)project.tracks.size() + 1;
        addTrackWithName("TRACK " + String(count), core::TrackType::Instrument);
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

    core::Project project;
    bool pianoMode = false;
    TextButton arrangementButton, pianoRollButton, addTrackButton, addNoteButton;
    TextButton saveButton, openButton, importMidiButton, exportMidiButton;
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
