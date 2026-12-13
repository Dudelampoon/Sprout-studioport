// MidiDragIOS.h — native UIDragInteraction drag-out for iOS (v5).
//
// JUCE's DragAndDropContainer::performExternalDragDropOfFiles is a stub
// on iOS (juce_Windowing_ios.mm: "jassertfalse; // no such thing on
// iOS!", verified in JUCE 9.0.5 source), so Sprout drives the drag
// natively: a UIDragInteraction attached to the editor's UIView. The
// interaction stays attached; at each drag start its delegate writes a
// fresh .mid (via fileProvider) and at session end onDragEnded runs
// (the caller deletes the temp file there).
//
// Only compiled on Apple (see CMakeLists.txt); the editor calls it
// under #if JUCE_IOS. Nothing in this header is available on Linux,
// where the JUCE drag path is used instead.

#pragma once

#include <array>
#include <functional>

#include <juce_gui_basics/juce_gui_basics.h>

namespace sprout {

// Attaches a UIDragInteraction to `nativeView` (the editor's UIView,
// from ComponentPeer::getNativeHandle()). handleRect is the drag-handle
// rect and laneRects the three lane rects, all in the view's
// coordinates. A drag starting inside the handle drags the Bundle
// (layer -1); inside a lane drags that lane (0..2); anywhere else
// starts no drag. fileProvider(layer) is called at drag start and must
// return the freshly written .mid to drag (empty File = no drag).
// onDragEnded(file) is called when the session ends (drop or cancel).
// Returns false if the interaction could not be attached.
// The interaction + delegate live as long as the view; call
// detachNativeMidiDrag() when the editor goes away (best effort — the
// view's dealloc releases them anyway). fileProvider must stay valid
// while the interaction is attached; it is only ever called while the
// editor (and its processor) are alive — the processor outlives its
// editor in JUCE, so the capture is safe.
bool attachNativeMidiDrag(void* nativeView, juce::Rectangle<float> handleRect,
                          std::array<juce::Rectangle<float>, 3> laneRects,
                          std::function<juce::File(int)> fileProvider,
                          std::function<void(const juce::File&)> onDragEnded);

// Removes the interaction attached by attachNativeMidiDrag (no-op if
// none was attached).
void detachNativeMidiDrag(void* nativeView);

} // namespace sprout
