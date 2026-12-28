#include "../Source/Core/ProjectModel.h"

#include <iostream>
#include <string>

using namespace kubilay::core;

namespace {
int failures = 0;

void check(bool condition, const char* description) {
    if (!condition) {
        std::cerr << "FAILED: " << description << '\n';
        ++failures;
    }
}
}

int main() {
    Project project;
    project.id = "project-1";
    project.name = "First Session";

    Track melody;
    melody.id = "track-1";
    melody.name = "MELODY";
    Clip clip;
    clip.id = "clip-1";
    clip.name = "Verse idea";
    clip.lengthTicks = 480;
    clip.notes.push_back(Note{0, 480, 64, 110, 1});
    melody.clips.push_back(clip);
    project.tracks.push_back(melody);

    Section intro;
    intro.id = "section-1";
    intro.name = "Intro";
    intro.type = SectionType::Intro;
    project.sections.push_back(intro);

    check(validateProject(project).empty(), "valid project is accepted");

    auto invalid = project;
    invalid.tempoBpm = 0.0;
    check(!validateProject(invalid).empty(), "tempo below range is rejected");

    invalid = project;
    invalid.tracks[0].clips[0].notes[0].noteNumber = 128;
    check(!validateProject(invalid).empty(), "MIDI note above 127 is rejected");

    invalid = project;
    invalid.tracks[0].clips[0].lengthTicks = 0;
    check(!validateProject(invalid).empty(), "zero-length clip is rejected");

    invalid = project;
    invalid.tracks[0].clips[0].notes[0].startTick = 400;
    invalid.tracks[0].clips[0].notes[0].lengthTicks = 200;
    check(!validateProject(invalid).empty(), "note extending beyond clip is rejected");

    invalid = project;
    invalid.tracks[0].clips[0].id = invalid.tracks[0].id;
    check(!validateProject(invalid).empty(), "duplicate IDs are rejected");

    invalid = project;
    invalid.tracks[0].pan = 1.1f;
    check(!validateProject(invalid).empty(), "pan outside range is rejected");

    invalid = project;
    invalid.tracks[0].gainDb = 30.0f;
    check(!validateProject(invalid).empty(), "gain above +24 dB is rejected");

    invalid = project;
    invalid.tracks[0].clips[0].sourceAssetId = "missing-asset";
    check(!validateProject(invalid).empty(), "missing asset reference is rejected");

    invalid = project;
    invalid.tracks[0].clips[0].notes[0].lengthTicks = 0x7fffffffffffffffLL;
    check(!validateProject(invalid).empty(), "oversized note length is rejected safely");

    if (failures != 0) {
        std::cerr << failures << " project model test(s) failed.\n";
        return 1;
    }

    std::cout << "Core project model validation passed (9 checks).\n";
    return 0;
}
