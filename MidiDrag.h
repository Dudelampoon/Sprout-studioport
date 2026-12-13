// MidiDrag.h — temp .mid file handling for drag-and-drop (v5).
//
// The drag writes the selected idea to a real temp .mid file (hosts
// accept file drops onto tracks — raw MIDI data is not enough), hands
// the file to the OS drag, and deletes it when the drag ends (drop or
// cancel). The file is byte-identical to what the Standalone export
// writes: Bundle uses writeIdeaMidiFile, a single lane uses
// writeOneLayerMidiFile (same MidiExport writers).

#pragma once

#include "../Engine/IdeaGenerator.h"

#include <array>
#include <juce_audio_basics/juce_audio_basics.h>

namespace sprout {

// Layer for a drag file: -1 = Bundle (all three layers), 0..2 = one lane.
inline constexpr int kDragBundle = -1;
inline constexpr int kDragNoLayer = -2; // no drag source under the pointer

// File name for a drag: "Sprout-<IdeaName>[-<layer>].mid", sanitised
// (idea names are two words, e.g. "Velvet Static" -> "Velvet-Static").
// Cubasis names the imported clip from the file name, so it stays
// human-readable — no timestamps or counters in the name.
juce::String dragFileName(const Generation& generation, int ideaIndex, int layer);

// Writes the selected idea (Bundle or one lane) to a fresh temp file
// under the OS temp directory and returns it; returns an empty File
// on failure (bad idea/layer, or the write failed). The name is made
// unique among live files (a "-2", "-3"... suffix is added only if a
// file with that name already exists, e.g. two drags overlapping),
// and the writers delete the target before writing (FileOutputStream
// appends — the v2 export bug), so a drag file is never a
// concatenation of two writes.
//
// v6: `include` applies to a Bundle drag only — it is the audible
// lanes {chords, melody, bass} (mute/solo), so a Bundle drag carries
// only what you hear. A Bundle with no included lane returns an empty
// File WITHOUT writing anything (the all-muted case: no drag starts).
// A per-lane drag ignores `include` entirely — dragging from a lane
// strip always drags that lane, even if it is muted.
juce::File writeDragMidiFile(const Generation& generation, int ideaIndex,
                             double bpm, int transposeSemitones, int layer,
                             const std::array<bool, 3>& include = {true, true, true});

// Deletes a drag temp file if it exists. Safe to call on an empty File
// or a file that is already gone.
void deleteDragMidiFile(const juce::File& file);

// The directory drag temp files live in (created on demand).
// TempDirectory/SproutDrag.
juce::File dragTempDirectory();

} // namespace sprout
