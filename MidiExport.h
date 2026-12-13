// MidiExport.h — write one Sprout idea as a Standard MIDI File.
// Standalone app only (the AUv3 extension cannot show a file chooser).
// Format: type 1, PPQ 480, three tracks — chords (ch 1), melody (ch 2),
// bass (ch 3) — plus a tempo track. Transpose is applied, so the file
// matches what you hear.

#pragma once

#include "../Engine/IdeaGenerator.h"

#include <array>
#include <juce_audio_basics/juce_audio_basics.h>

namespace sprout {

// Writes the selected idea to `file`. Returns false on write failure.
bool writeIdeaMidiFile(const Generation& generation, int ideaIndex,
                       double bpm, int transposeSemitones,
                       const juce::File& file);

// v6: like writeIdeaMidiFile, but only the layers in `include`
// {chords, melody, bass} get a track (the tempo track is always
// first). The Bundle drag uses it so a drag carries only the audible
// lanes — muted lanes are left out, a soloed lane is the only one in.
// The plain writer is the all-included case.
bool writeIdeaMidiFileMasked(const Generation& generation, int ideaIndex,
                             double bpm, int transposeSemitones,
                             const juce::File& file,
                             const std::array<bool, 3>& include);

// Writes the selected idea as three files, one per layer:
// <stem>_chords.mid, <stem>_melody.mid, <stem>_bass.mid (the stem is
// `file` without its extension). Returns false if any write fails.
bool writeIdeaMidiFilesSplit(const Generation& generation, int ideaIndex,
                             double bpm, int transposeSemitones,
                             const juce::File& stemFile);

// Writes one layer as a file with a tempo track + one layer track
// (chords ch 1, melody ch 2, bass ch 3 — the same channel the Bundle
// writer uses for that layer). Used by the Split writer and by the
// v5 drag-and-drop (a per-lane drag). Returns false on write failure.
bool writeOneLayerMidiFile(const Layer& layer, int channel, double bpm,
                           int transposeSemitones, const juce::File& file);

} // namespace sprout
