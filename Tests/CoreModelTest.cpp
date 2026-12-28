#include "../Source/Core/ProjectModel.h"

#include <cassert>
#include <iostream>

using namespace kubilay::core;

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
    clip.notes.push_back(Note{0, 480, 64, 110, 1});
    melody.clips.push_back(clip);
    project.tracks.push_back(melody);

    Section intro;
    intro.id = "section-1";
    intro.name = "Intro";
    intro.type = SectionType::Intro;
    project.sections.push_back(intro);

    assert(validateProject(project).empty());

    auto invalid = project;
    invalid.tempoBpm = 0.0;
    assert(!validateProject(invalid).empty());

    invalid = project;
    invalid.tracks[0].clips[0].notes[0].noteNumber = 128;
    assert(!validateProject(invalid).empty());

    invalid = project;
    invalid.tracks[0].clips[0].lengthTicks = 0;
    assert(!validateProject(invalid).empty());

    std::cout << "Core project model validation passed.\n";
    return 0;
}
