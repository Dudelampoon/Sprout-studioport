// MidiDragIOS.mm — see MidiDragIOS.h.
//
// Native iOS drag-out: JUCE has no drag-out on iOS at all (its
// performExternalDragDropOfFiles is a stub that returns false), so this
// file talks to UIKit directly. A UIDragInteraction is attached to the
// editor's UIView; its delegate writes a fresh .mid at drag start and
// deletes it when the session ends.
//
// Assumes ARC (the Xcode project default — JUCE's own .mm files build
// the same way). Compiled on Apple only (CMake guards it out on Linux);
// on Linux this file is never compiled, so it cannot be checked here —
// the GitHub Actions iOS build is the first compile of this file.
// Keep it small and boring for that reason.

#include "MidiDragIOS.h"

#if JUCE_IOS
#import <UIKit/UIKit.h>
#import <objc/runtime.h>

namespace sprout {
namespace {

// Associated-object keys (unique addresses — the standard pattern).
static const void* kSproutDragInteractionKey = &kSproutDragInteractionKey;
static const void* kSproutDragDelegateKey = &kSproutDragDelegateKey;

// The delegate: holds the drag-source rects + the two blocks. The
// interaction's delegate property is weak, so the delegate is retained
// by an associated object on the view (same lifetime as the view).
@interface SproutDragDelegate : NSObject <UIDragInteractionDelegate>
- (instancetype)initWithHandleRect:(CGRect)handleRect
                         laneRects:(std::array<CGRect, 3>)laneRects
                      fileProvider:(std::function<juce::File(int)>)fileProvider
                       onDragEnded:(std::function<void(const juce::File&)>)onDragEnded;
@end

@implementation SproutDragDelegate {
    CGRect _handleRect;
    std::array<CGRect, 3> _laneRects;
    std::function<juce::File(int)> _fileProvider;
    std::function<void(const juce::File&)> _onDragEnded;
    juce::File _currentFile; // the .mid of the drag in progress, if any
}

- (instancetype)initWithHandleRect:(CGRect)handleRect
                         laneRects:(std::array<CGRect, 3>)laneRects
                      fileProvider:(std::function<juce::File(int)>)fileProvider
                       onDragEnded:(std::function<void(const juce::File&)>)onDragEnded {
    if (self = [super init]) {
        _handleRect = handleRect;
        _laneRects = laneRects;
        _fileProvider = fileProvider;
        _onDragEnded = onDragEnded;
    }
    return self;
}

// Which layer, if any, the drag starts from (-1 Bundle, 0..2 lane,
// -2 none). The touch point is in the view's coordinates.
- (int)layerForPoint:(CGPoint)point {
    if (CGRectContainsPoint(_handleRect, point))
        return -1;
    for (int i = 0; i < 3; ++i)
        if (CGRectContainsPoint(_laneRects[i], point))
            return i;
    return -2;
}

- (NSArray<UIDragItem *> *)dragInteraction:(UIDragInteraction *)interaction
                itemsForBeginningSession:(id<UIDragSession>)session {
    (void) interaction;
    UIView* view = interaction.view;
    if (view == nil)
        return @[];
    const CGPoint point = [session locationInView:view];
    const int layer = [self layerForPoint:point];
    if (layer == -2)
        return @[]; // not a drag source — no drag starts
    _currentFile = _fileProvider(layer);
    if (_currentFile == juce::File{})
        return @[];
    NSURL* fileURL = [NSURL fileURLWithPath:_currentFile.getFullPathName().toNSString()];
    // initWithContentsOfURL: vends the file; the UTI comes from the
    // .mid extension (public.midi-audio). The receiving app gets a
    // file URL it can copy in.
    NSItemProvider* provider = [[NSItemProvider alloc] initWithContentsOfURL:fileURL];
    UIDragItem* item = [[UIDragItem alloc] initWithItemProvider:provider];
    return @[item];
}

- (void)dragInteraction:(UIDragInteraction *)interaction
                session:(id<UIDragSession>)session
   didEndWithOperation:(UIDropOperation)operation {
    (void) interaction;
    (void) session;
    (void) operation;
    if (_currentFile != juce::File{} && _onDragEnded) {
        _onDragEnded(_currentFile);
        _currentFile = juce::File{};
    }
}

@end

CGRect toCGRect(juce::Rectangle<float> r) {
    return CGRectMake(r.getX(), r.getY(), r.getWidth(), r.getHeight());
}

} // namespace

bool attachNativeMidiDrag(void* nativeView, juce::Rectangle<float> handleRect,
                          std::array<juce::Rectangle<float>, 3> laneRects,
                          std::function<juce::File(int)> fileProvider,
                          std::function<void(const juce::File&)> onDragEnded) {
    UIView* view = static_cast<UIView*>(nativeView);
    if (view == nil)
        return false;
    // Already attached: don't stack a second interaction on the view.
    if (objc_getAssociatedObject(view, kSproutDragInteractionKey) != nil)
        return true;
    std::array<CGRect, 3> laneCGRects = {toCGRect(laneRects[0]), toCGRect(laneRects[1]),
                                         toCGRect(laneRects[2])};
    SproutDragDelegate* delegate = [[SproutDragDelegate alloc]
        initWithHandleRect:toCGRect(handleRect)
                 laneRects:laneCGRects
              fileProvider:fileProvider
               onDragEnded:onDragEnded];
    UIDragInteraction* interaction = [[UIDragInteraction alloc] initWithDelegate:delegate];
    [view addInteraction:interaction];
    // Retain both for the view's lifetime (the interaction's delegate
    // property is weak; the view retains its interactions).
    objc_setAssociatedObject(view, kSproutDragInteractionKey, interaction,
                             OBJC_ASSOCIATION_RETAIN_NONATOMIC);
    objc_setAssociatedObject(view, kSproutDragDelegateKey, delegate,
                             OBJC_ASSOCIATION_RETAIN_NONATOMIC);
    return true;
}

void detachNativeMidiDrag(void* nativeView) {
    UIView* view = static_cast<UIView*>(nativeView);
    if (view == nil)
        return;
    UIDragInteraction* interaction = objc_getAssociatedObject(view, kSproutDragInteractionKey);
    if (interaction != nil)
        [view removeInteraction:interaction];
    objc_setAssociatedObject(view, kSproutDragInteractionKey, nil,
                             OBJC_ASSOCIATION_RETAIN_NONATOMIC);
    objc_setAssociatedObject(view, kSproutDragDelegateKey, nil,
                             OBJC_ASSOCIATION_RETAIN_NONATOMIC);
}

} // namespace sprout

#endif // JUCE_IOS
