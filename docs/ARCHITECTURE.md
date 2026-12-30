# Architecture Decision — Hybrid Product

## Decision

Build a standalone JUCE desktop application as the primary product and keep the existing VST3 as a companion integration target. Share a platform-neutral Core model between both targets.

## Layers

- Core: project, track, clip, note, section, asset, IDs, validation, versioned serialization.
- Audio: playback clock, instrument abstraction, sampler/synth voices, mixer, effects, offline render.
- MIDI: import/export and mapping between MIDI files and Core clips.
- Analysis: audio decoding and background BPM/key/chord/section/instrument analysis.
- Catalog: local audio-file indexing and VST3 metadata inventory; optional isolated plugin host later.
- Composition: deterministic generators first, then replaceable AI provider adapters. Generated output becomes ordinary editable Core data.
- UI: arrangement, piano roll, mixer, analysis, catalog, and workflow screens.
- Integration: companion VST3 and standard MIDI/WAV interchange with DAWs.

## Threading rules

The audio callback may read prepared immutable or lock-free playback data and write audio. It must not allocate unpredictably, access disk, scan plugins, call a network service, or run AI inference. Analysis, indexing, and generation run on worker threads. Results are validated and committed to the project model outside the audio callback.

## Initial implementation sequence

1. Product boundary and project schema.
2. Core project data model and validation.
3. Versioned serialization and round-trip tests.
4. MIDI import/export and piano-roll editing.
5. Arrangement timeline and playback scheduling.
6. Track audio engine, mixer, and offline render.
7. Reference import and measurable analysis.
8. Local plugin/sample catalog.
9. Generation provider interface and deterministic baseline generators.
10. AI providers, workflow modes, and end-to-end host testing.

## Existing prototype disposition

Keep the existing JUCE VST3 target, synth, and CI as a prototype/companion. Do not expand its monolithic Plugin.cpp into the entire application. Extract reusable behavior behind Core/Audio interfaces incrementally. The current step sequencer is a temporary prototype UI, not the final arrangement model.
