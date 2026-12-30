# KUB1LAY AI MUSIC STUDIO

A hybrid music-production product: a standalone desktop studio is the primary application, with a companion FL Studio VST3 for focused integration and standard MIDI/WAV exchange.

## Current honest status

The existing VST3 remains an early JUCE prototype. It currently contains:
- A basic internal synthesizer and MIDI input.
- A four-row, 16-step pattern sequencer (MELODY, DRUMS, BASS, 808).
- A deterministic starter pattern button, BPM control, Play/Stop, and master gain.
- Basic host state persistence for the prototype's parameters and pattern.

It is **not** an AI music producer yet. It does not currently implement reference-song analysis, AI generation, plugin/preset scanning, a piano roll, MIDI file import/export, full arrangement, track mixer/effects, stem separation, or a complete project/session file.

## New foundation branch

The `architecture/hybrid-core-foundation` branch starts the architecture refactor without deleting the working prototype:
- `docs/PRODUCT_SCOPE.md`: product decision and acceptance principles.
- `docs/ARCHITECTURE.md`: module boundaries and threading rules.
- `docs/PROJECT_FORMAT.md`: initial project data format.
- `Source/Core/ProjectModel.*`: host/UI-independent project model and validation.
- `Tests/CoreModelTest.cpp`: core model validation tests.

## Product architecture

1. Standalone desktop application owns project, arrangement, piano roll, mixer, analysis, AI workflows, and export.
2. Companion VST3 provides DAW integration.
3. Shared Core model represents tracks, clips, notes, sections, and assets.
4. Analysis, plugin scanning, and AI work run off the real-time audio thread.
5. FL Studio proprietary internals are not assumed to be controllable from a third-party plugin.

## Build

Windows CI builds the VST3 and runs the engine and core-model tests. A successful CI build does not by itself prove loading in FL Studio 2026; that requires a separate DAW smoke test.

JUCE licensing must be reviewed before distribution or commercial release.
