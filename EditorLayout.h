// EditorLayout.h — Sprout editor geometry (plain C++, no JUCE).
//
// v3: the MIDI section is the centrepiece and the X/Y pad is a compact
// panel. The MIDI section (large pattern display + arrow browser +
// 8 idea cards) takes the space the X/Y pad used to occupy; the pad
// moved to the smaller slot where the MIDI section was. The tag bar +
// SPROUT button stay at the top, the layer bar stays next to/under the
// pad. Tests assert the MIDI section's area is larger than the pad's.
//
// v4: finger-sized controls throughout. Every tappable control is at
// least 36 px in its smaller dimension (primary actions 40-44 px);
// the X ASSIGN slots are 44 px tap-to-cycle buttons; the layer bar is
// 64 px tall with a name header and a 44 px control row (power, solo,
// velocity trim, REGEN, LOCK per lane). The pattern dots that used to
// sit in the layer bar are gone (they duplicated the idea cards and
// were too small to tap).
//
// v5: the pattern display gains a 52 px header strip with a 44 x 44 px
// drag handle at the top-right (grip dots + "DRAG") — dragging from it
// drags the selected idea as a Bundle; dragging from a lane strip
// drags only that lane. The lanes start below the header (local y 60).
//
// All rectangles are {x, y, width, height} in editor pixels; the
// editor is 980 x 720.

#pragma once

namespace sprout {
namespace layout {

struct Rect {
    int x, y, w, h;
    constexpr int area() const { return w * h; }
};

inline constexpr int kEditorWidth = 980;
inline constexpr int kEditorHeight = 720;

// Minimum finger target (smaller dimension) for any tappable control.
// Primary actions (SPROUT, idea arrows, X ASSIGN, REGEN/LOCK, view
// buttons) are 40-44 px; nothing interactive is below 36 px.
inline constexpr int kMinTouchTarget = 36;

// Header: title left, TUTORIAL right.
inline constexpr Rect kHeader{20, 12, 940, 44};
// Tag bar: tag prompt + Key & Scale + bars + BPM + density + swing.
inline constexpr Rect kTagBar{20, 58, 940, 36};
// Idea browser row: < name > with 40 x 40 arrow buttons.
inline constexpr Rect kIdeaBrowser{20, 140, 940, 40};
inline constexpr int kIdeaArrowSize = 40;
// MIDI section centrepiece: the selected idea's pattern, all three
// layers colour-coded (chords orange / melody yellow / bass pink),
// with a large playhead.
inline constexpr Rect kPatternView{20, 180, 620, 272};
// Drag handle on the pattern display (v5): a 44 x 44 px pill at the
// top-right of the pattern view's header strip, grip dots + "DRAG".
// Dragging from it drags the selected idea as a Bundle; dragging from
// a lane strip drags only that lane. The header strip is 52 px tall;
// the lanes start below it (local y 60) and run full width.
inline constexpr int kPatternHeaderHeight = 52;
inline constexpr int kPatternLanesTop = 60;
inline constexpr int kPatternLanesBottomPad = 14;
inline constexpr int kDragHandleSize = 44;
inline constexpr Rect kDragHandle{562, 4, 44, 44}; // local to the pattern view
// Compact X/Y pad (was the centrepiece in v2).
inline constexpr Rect kXyPad{656, 180, 304, 188};
// X ASSIGN row under the pad: three tap-to-cycle CC buttons, 44 px tall.
inline constexpr Rect kXAssignRow{656, 376, 304, 84};
inline constexpr int kXAssignButtonHeight = 44;
// Idea cards: bigger than v2 (110 x 88), each with three mini
// pattern strips (one per layer, colour-coded).
inline constexpr Rect kIdeaCards{20, 460, 940, 88};
inline constexpr int kIdeaCardWidth = 110;
inline constexpr int kIdeaCardHeight = 88;
// Layer bar: per-lane name header + 44 px control row (power, solo,
// velocity trim, REGEN, LOCK). Three groups of 300 px.
inline constexpr Rect kLayerBar{20, 550, 940, 64};
inline constexpr int kLayerBarGroupWidth = 300;
inline constexpr int kLayerBarControlHeight = 44;
// Bottom bar: transport / export / view switch.
//
// v7: the key display is a real button, not a label — a bordered pill
// 44 px tall ("KEY  C minor  v") that opens the key picker overlay.
// The 4/8 BAR toggle matches it at 44 px tall. The picker itself is
// an in-editor overlay (no separate window): a 520 x 412 panel with
// a 4 x 6 grid of 44 px key buttons (major/minor paired per key) and
// a full-width "Random key" row at the bottom.
inline constexpr Rect kBottomBar{20, 620, 940, 92};
inline constexpr Rect kKeyButton{700, 620, 180, 44};

} // namespace layout
} // namespace sprout
