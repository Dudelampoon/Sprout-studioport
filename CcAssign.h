// CcAssign.h — the X ASSIGN model (plain C++, no JUCE dependency).
//
// Sprout is MIDI-only (v3): it never makes sound, so the X/Y pad's X
// axis drives MIDI CCs instead of audio FX. Three slots; each holds a
// CC number (0..127) or -1 = Off. The morph value (0..1) maps linearly
// to a CC value (0..127). Defaults: slot 1 = CC74 (filter cutoff),
// slot 2 = CC71 (resonance), slot 3 = CC11 (expression) — the
// conventional CCs a track instrument is most likely to respond to.

#pragma once

#include <algorithm>
#include <cmath>

namespace sprout {

struct XAssign {
    int cc[3] = {74, 71, 11}; // -1 = Off
};

inline XAssign defaultXAssign() { return XAssign{}; }

// Morph (0..1) -> CC value (0..127), rounded.
inline int xMorphToCcValue(float morph) {
    morph = std::max(0.0f, std::min(1.0f, morph));
    return static_cast<int>(std::round(morph * 127.0f));
}

// Tap-to-cycle list for the X ASSIGN slot buttons (v4): tapping a
// slot's button steps to the next CC in this list (wrapping). The
// list is the CCs a track instrument is most likely to respond to;
// -1 = Off. A value not in the list (e.g. set by host automation)
// cycles back to the first entry, CC74.
inline constexpr int kXAssignCycle[] = {74, 71, 11, 1, 7, 10, 91, 93, 94, 95, 21, 22, 23, -1};
inline constexpr int kXAssignCycleSize = 14;

inline int nextXAssignCc(int current) {
    for (int i = 0; i < kXAssignCycleSize; ++i) {
        if (kXAssignCycle[i] == current)
            return kXAssignCycle[(i + 1) % kXAssignCycleSize];
    }
    return kXAssignCycle[0];
}

} // namespace sprout
