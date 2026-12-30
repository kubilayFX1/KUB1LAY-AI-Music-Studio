# Project Format — Initial Schema

The project format is versioned JSON (human-readable first; binary assets remain external).

## Top-level fields

- schemaVersion: integer, starts at 1.
- projectId: stable project identifier.
- name: user-facing project name.
- tempoBpm: project tempo.
- timeSignature: numerator and denominator.
- ppq: ticks per quarter note; initial default 960.
- tracks: ordered track objects.
- sections: named timeline ranges such as intro, verse, chorus, bridge, drop, outro.
- assets: project-relative references to source audio, samples, and rendered files.
- metadata: optional creation/update and generation provenance.

## Track

- id, name, type, color, muted, solo, gainDb, pan.
- clips: ordered clips belonging to the track.

## Clip

- id, name, startTick, lengthTicks, sourceAssetId (optional).
- notes: MIDI note events with startTick, lengthTicks, noteNumber, velocity, channel.
- Pattern/audio clip representation will be extended without breaking schemaVersion compatibility.

## Asset

- id, relativePath, mediaType, contentHash (optional), sampleRate (optional), channels (optional).

## Compatibility

Readers must reject unsupported future schema versions clearly. Migrations must be explicit and tested. Absolute paths are not portable project references; if an external asset is missing, the application must report it and allow relinking.
