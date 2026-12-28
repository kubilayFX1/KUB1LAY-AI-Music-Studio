# KUB1LAY AI MUSIC STUDIO — Product Scope

## Product decision

The product is a **hybrid system**:
1. A standalone desktop production application owns the full project, analysis, arrangement, piano roll, mixer, AI workflows, and export.
2. A companion FL Studio VST3 provides focused integration and can exchange standard MIDI/audio where technically supported.

The VST3 is not expected to control FL Studio's private channels, FLEX, Sytrus, Harmor, or DirectWave internals. Those remain host-owned. Any in-plugin hosting of third-party VST3 instruments is a separate, optional subsystem and must respect plugin licensing.

## Product principles

- Never label deterministic rules as AI.
- Every generated result must be editable and reproducible where possible.
- Audio-thread code must never perform network calls, disk scanning, model inference, or blocking work.
- Missing capabilities must be shown as unavailable, not simulated.
- Project data must be independent of UI and audio-engine implementation.
- Use portable project-relative asset references; do not silently depend on machine-specific absolute paths.

## Core workflows

1. Create/open a project and define tempo, meter, key, tracks, clips, and sections.
2. Import a WAV/MP3 reference and run background analysis.
3. Review BPM, key, chords, sections, and instrument/stem hypotheses with confidence values.
4. Generate editable MIDI/audio parts for selected tracks.
5. Arrange sections on a timeline and edit notes in a piano roll.
6. Select instruments/samples from an indexed local catalog.
7. Mix tracks and export MIDI/WAV.
8. Save/reopen the complete project with all asset references and generation metadata.

## Modes

- MANUAL: user authors and edits all musical content.
- AI-ASSISTED: AI proposes editable changes; user approves them.
- AUTO: AI creates a draft arrangement; user retains full control and can inspect every result.

## Non-goals / constraints

- No promise of direct control over proprietary FL Studio internals.
- No assumption that every installed plugin exposes searchable presets.
- No model/API provider is selected until cost, privacy, latency, and licensing are reviewed.
- Stem separation and high-quality source separation may require substantial local compute or an external service.
- Plugin scanning/hosting must be isolated from the main application because malformed plugins can crash a host.

## Acceptance rule

A feature is complete only when its implementation, automated tests, user-visible behavior, and documented limitations agree. A successful compile alone is not feature acceptance.
