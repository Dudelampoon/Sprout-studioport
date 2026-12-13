// SproutEditor.h — plugin UI, Spawn-style look (dark interface,
// warm yellow -> orange -> red gradient accent, colourful ringed X/Y
// pad, per-layer colours: melody yellow, chords orange, bass pink).
//
// Layout v3 (980 x 720): header (title + TUTORIAL), tag prompt bar
// (top-centre, opens the Genre & Style / Mood dropdown with Key &
// Scale behind an OFF-by-default toggle), big centred SPROUT button,
// idea row (< name > + 8 bigger mini-cards), the MIDI section as the
// large centrepiece (a big pattern display with all three layers
// colour-coded) with the X/Y pad as a compact panel to its right and
// the X ASSIGN row under it, the layer bar (name header + power /
// solo / velocity trim / REGEN / LOCK per lane), and the bottom bar
// (MIDI export, transport, view icons, key display, 4/8 BAR toggle).
// The bars icon opens the piano roll; the loop keeps playing while you
// browse. The TUTORIAL button opens a tutorial view ("HOW TO DIAL IN
// THE SOUND"); it never touches a parameter.
//
// v4: every tappable control is at least 36 px in its smaller
// dimension (primary actions 40-44 px). X ASSIGN slots are tap-to-cycle
// buttons (no double-tap text field). Each lane has its own REGEN and
// LOCK button in the layer bar, independent across lanes.
//
// MIDI ONLY (v3): no presets, no preset browser, no in-app sounds, no
// spectrogram, no audio FX panel. The X/Y pad's X axis drives three
// assignable MIDI CCs (X ASSIGN row, defaults CC74 / CC71 / CC11).
// The Standalone app's PLAY button runs the visual playhead only —
// it makes no sound.
//
// v5: drag-and-drop of MIDI out of the plugin — a 44 x 44 px handle on
// the pattern display drags the selected idea as a Bundle; dragging
// from a lane strip drags only that lane. The drag writes a temp .mid
// (same writers as the export) and deletes it when the drag ends.
// Live record-through is untouched: the drag never pauses, mutes, or
// resets the player, and Cubasis's "Rec to track" still captures the
// live stream (see the tutorial tab + README).
//
// v7: the bottom bar's key display is a real button, not a label —
// a bordered 44 px pill ("KEY  C minor  v") that opens an in-editor
// key picker overlay (all 12 keys x major/minor, plus a "Random key"
// row). Picking a key turns Key & Scale ON and regenerates the
// current 8 ideas in the new key from the same seed, so the ideas
// keep their shape; locked lanes stay frozen (see
// SproutAudioProcessor::regenerateInKey). The old dropdown key/scale
// controls are still there and agree with the button (same
// parameters); the button is the obvious path.

#pragma once

#include <array>
#include <functional>
#include <memory>
#include <vector>

#include <juce_audio_processors/juce_audio_processors.h>
#include <juce_gui_basics/juce_gui_basics.h>

#include "../Engine/IdeaGenerator.h"
#include "MidiDrag.h"

class SproutAudioProcessor;

class SproutEditor : public juce::AudioProcessorEditor,
                     private juce::Timer,
                     private juce::AudioProcessorValueTreeState::Listener {
public:
    explicit SproutEditor(SproutAudioProcessor& processor);
    ~SproutEditor() override;

    void paint(juce::Graphics& g) override;
    void resized() override;

    // v5 drag test seams: forward to the pattern view (its class is
    // private, so the editor test reaches the drag state through these).
    juce::Rectangle<int> getPatternDragHandleBounds() const;
    int patternDragLayerAtPoint(juce::Point<float> point) const;
    bool isPatternDraggingMidi() const;
    juce::File getPatternDragFile() const;
    // v6 drag test seam: the status label text (shows the all-muted
    // hint after a refused Bundle drag).
    juce::String getStatusLabelText() const { return statusLabel_.getText(); }
    // v7 key test seams: the key button (a real TextButton, 44 px
    // tall), the picker's visibility, and the picker itself so the
    // test can enumerate its 24 key entries + Random row.
    juce::Rectangle<int> getKeyButtonBounds() const { return keyButton_.getBounds(); }
    juce::String getKeyButtonText() const { return keyButton_.getButtonText(); }
    bool isKeyPickerVisible() const { return keyPicker_.isVisible(); }
    juce::Component* getKeyPickerComponent() { return &keyPicker_; }

private:
    enum class View { Sound, PianoRoll, Tutorial };

    // One mini idea card: piano-roll strips (melody yellow, chords
    // orange, bass pink) + the idea's name + playhead when playing.
    // Bigger in v3 (110 x 88): the strips have room to breathe.
    class IdeaCard : public juce::Component {
    public:
        IdeaCard();
        void setData(const sprout::Idea* idea, const juce::String& name,
                     double loopBeats, int index, bool selected,
                     double loopPos, bool playing);
        void setPlayhead(double loopPos, bool playing);
        void paint(juce::Graphics& g) override;
        void mouseUp(const juce::MouseEvent& event) override;
        std::function<void(int)> onSelect;

    private:
        const sprout::Idea* idea_ = nullptr;
        juce::String name_;
        double loopBeats_ = 16.0;
        int index_ = 0;
        bool selected_ = false;
        double loopPos_ = 0.0;
        bool playing_ = false;
    };

    // X/Y pad: drag to set pitch transpose (Y, +/-12 semitones) and CC
    // morph (X, 0..1, drives the X ASSIGN CCs). Warm concentric rings
    // around a white dot, like Spawn's colourful strip. The dot shows
    // the parameter values.
    class XyPad : public juce::Component {
    public:
        XyPad();
        void setPosition(float x, float y); // normalised 0..1
        void paint(juce::Graphics& g) override;
        void mouseDown(const juce::MouseEvent& event) override;
        void mouseDrag(const juce::MouseEvent& event) override;
        std::function<void(float, float)> onChange; // (x, y) normalised

    private:
        void updateFromEvent(const juce::MouseEvent& event);
        float x_ = 0.0f;
        float y_ = 0.5f; // centre = no transpose
    };

    // The MIDI centrepiece: a large display of the selected idea, one
    // lane per layer (chords orange / melody yellow / bass pink), note
    // blocks drawn from the generation, with a large playhead while
    // playing.
    //
    // v5 — drag-and-drop: a 44 x 44 px handle pill ("DRAG", grip dots)
    // sits at the top-right of the pattern header strip. Dragging from
    // it drags the selected idea as a Bundle (all three lanes); dragging
    // from a lane strip drags only that lane. On desktop/Linux the drag
    // is JUCE's performExternalDragDropOfFiles with a temp .mid written
    // on the first drag movement (a tap writes nothing); on iOS the
    // native UIDragInteraction attached to the editor's UIView owns the
    // gesture (JUCE has no drag-out on iOS) and the JUCE path is
    // compiled out. Either way the drag never touches the player, so
    // the live MIDI stream keeps running during a drag.
    class IdeaPatternView : public juce::Component {
    public:
        explicit IdeaPatternView(SproutAudioProcessor& processor);
        void paint(juce::Graphics& g) override;
        void mouseDown(const juce::MouseEvent& event) override;
        void mouseDrag(const juce::MouseEvent& event) override;
        void mouseUp(const juce::MouseEvent& event) override;

        // Test seams (also used by the editor to attach the native iOS
        // drag): the handle rect and one lane's rect, in this
        // component's local coordinates, and which drag source a point
        // is in (-1 Bundle handle, 0..2 lane, -2 none).
        juce::Rectangle<int> getDragHandleBounds() const;
        juce::Rectangle<float> getLaneBounds(int layer) const;
        int dragLayerAtPoint(juce::Point<float> point) const;
        bool isDraggingMidi() const { return dragStarted_; }
        juce::File getCurrentDragFile() const { return dragFile_; }

    private:
        // Lane geometry shared by paint() and getLaneBounds(): the
        // lanes start below the 52 px header strip (local y 60) and
        // run to 14 px above the bottom, with 10 px between lanes.
        float laneTop(int layer) const;
        float laneHeight() const;

        SproutAudioProcessor& processor_;
        int dragLayer_ = sprout::kDragNoLayer; // armed drag source, -2 = none
        bool dragStarted_ = false;             // the OS drag is running
        juce::File dragFile_;                  // temp .mid of the drag in progress
    };

    // X ASSIGN row: the X axis of the pad drives three assignable MIDI
    // CCs. Each slot is a tap-to-cycle button (v4): tapping steps to
    // the next CC in the cycle list (74, 71, 11, 1, 7, 10, 91, 93, 94,
    // 95, 21, 22, 23, Off) — no typing, no double-tap. The button text
    // always shows the slot's current CC ("CC74" or "Off").
    class XAssignRow : public juce::Component {
    public:
        XAssignRow(SproutAudioProcessor& processor,
                   juce::AudioProcessorValueTreeState& apvts);
        void paint(juce::Graphics& g) override;
        void resized() override;
        void refresh(); // sync button texts from the parameters

    private:
        SproutAudioProcessor& processor_;
        juce::AudioProcessorValueTreeState& apvts_;
        std::array<juce::Label, 3> slotLabels_;
        std::array<juce::TextButton, 3> slotButtons_;
    };

    // Piano-roll editor for one layer of the selected idea: drag notes
    // to move them, drag note ends to resize, double-click a note to
    // delete it, double-click empty space to add one (snapped to the
    // scale and the 16th grid by the engine). Edits go straight to the
    // processor, so they play live and are what gets exported.
    class PianoRoll : public juce::Component {
    public:
        explicit PianoRoll(SproutAudioProcessor& processor);
        void setLayer(int layer);
        void refresh(); // re-read the current idea's notes
        void paint(juce::Graphics& g) override;
        void mouseDown(const juce::MouseEvent& event) override;
        void mouseDrag(const juce::MouseEvent& event) override;
        void mouseUp(const juce::MouseEvent& event) override;
        void mouseDoubleClick(const juce::MouseEvent& event) override;

    private:
        enum class DragMode { None, Move, Resize };
        int noteAtPoint(juce::Point<float> p, bool& nearRightEdge) const;
        int pitchAtY(float y) const;
        double beatAtX(float x) const;
        float xForBeat(double beat) const;
        float yForPitch(int pitch) const;

        SproutAudioProcessor& processor_;
        int layer_ = 1; // melody by default
        std::vector<sprout::Note> notes_; // local copy of the layer
        double loopBeats_ = 16.0;
        int selectedIdea_ = -1;

        DragMode dragMode_ = DragMode::None;
        int dragIndex_ = -1;
        sprout::Note dragOriginal_;
        sprout::Note dragPreview_;
        double dragGrabOffset_ = 0.0; // beats from note start to grab point
        bool dragChanged_ = false;
    };

    // Tag prompt dropdown: Genre & Style / Mood groups, Key & Scale
    // behind an OFF-by-default toggle at the bottom, plus Density /
    // Swing (and BPM in Standalone) setup sliders. Clicking outside
    // the panel closes it. No instrument picker: Sprout makes MIDI,
    // not sound.
    class TagDropdown : public juce::Component {
    public:
        TagDropdown(SproutAudioProcessor& processor,
                    juce::AudioProcessorValueTreeState& apvts, bool standalone);
        void paint(juce::Graphics& g) override;
        void mouseDown(const juce::MouseEvent& event) override;
        std::function<void()> onClose;
        void refresh(); // sync radio states + enable Key/Scale controls

    private:
        SproutAudioProcessor& processor_;
        juce::AudioProcessorValueTreeState& apvts_;
        std::vector<std::unique_ptr<juce::Label>> headingLabels_;
        std::array<juce::ToggleButton, 7> genreButtons_;
        std::array<juce::ToggleButton, 6> moodButtons_;
        juce::ToggleButton keyScaleToggle_;
        juce::ComboBox keyBox_;
        juce::ComboBox scaleBox_;
        juce::Slider densitySlider_;
        juce::Slider swingSlider_;
        juce::Slider bpmSlider_;

        using ButtonAttachment = juce::AudioProcessorValueTreeState::ButtonAttachment;
        using ComboAttachment = juce::AudioProcessorValueTreeState::ComboBoxAttachment;
        using SliderAttachment = juce::AudioProcessorValueTreeState::SliderAttachment;
        std::unique_ptr<ButtonAttachment> keyScaleAttachment_;
        std::unique_ptr<ComboAttachment> keyAttachment_;
        std::unique_ptr<ComboAttachment> scaleAttachment_;
        std::unique_ptr<SliderAttachment> densityAttachment_;
        std::unique_ptr<SliderAttachment> swingAttachment_;
        std::unique_ptr<SliderAttachment> bpmAttachment_;
    };

    // Key picker overlay (v7): an in-editor panel — no separate
    // window, so it works inside Cubasis's AUv3 popover. Panel at
    // (230, 150, 520, 412): a "KEY" title + close X, a 4 x 6 grid of
    // 44 px buttons (all 12 keys x major/minor, major/minor paired
    // per key), and a full-width "Random key" row at the bottom that
    // turns Key & Scale back OFF. Clicking outside the panel closes
    // it. The current key is highlighted (toggle state). The
    // component itself covers the whole editor (transparent); a click
    // outside the panel closes it.
    class KeyPickerOverlay : public juce::Component {
    public:
        KeyPickerOverlay();
        void paint(juce::Graphics& g) override;
        void mouseDown(const juce::MouseEvent& event) override;
        // Highlight the current key (or none, when Key & Scale is
        // OFF / Random).
        void refresh(int rootPc, int scale, bool keyScaleOn);
        std::function<void(int, int)> onPick; // (rootPc, scale)
        std::function<void()> onRandom;
        std::function<void()> onClose;

    private:
        std::array<std::unique_ptr<juce::ToggleButton>, 24> keyButtons_;
        juce::TextButton randomButton_;
        juce::TextButton closeButton_;
    };

    // The layer bar: name header + a 44 px control row per lane
    // (power, solo, velocity trim, REGEN, LOCK). Paints the panel; the
    // controls are children. REGEN re-rolls just that lane; LOCK
    // freezes it (SPROUT skips it, REGEN goes dim). The old pattern
    // dots are gone in v4 — they duplicated the idea cards and were
    // too small to tap.
    class LayerBar : public juce::Component {
    public:
        explicit LayerBar(SproutAudioProcessor& processor);
        void paint(juce::Graphics& g) override;
        void resized() override;
        std::array<juce::ToggleButton, 3> powerButtons_;
        std::array<juce::Label, 3> layerNameLabels_;
        std::array<juce::ToggleButton, 3> soloButtons_;
        std::array<juce::Slider, 3> velocitySliders_;
        std::array<juce::TextButton, 3> regenButtons_;
        std::array<juce::ToggleButton, 3> lockButtons_;

    private:
        SproutAudioProcessor& processor_;
    };

    // Warm theme: gradient SPROUT button, pill toggles, circular power
    // buttons, dark combo boxes. (Same visual language as SpaceDuck's
    // LookAndFeel, re-coloured warm.)
    class SproutLookAndFeel : public juce::LookAndFeel_V4 {
    public:
        SproutLookAndFeel();
        void drawButtonBackground(juce::Graphics& g, juce::Button& button,
                                  const juce::Colour& backgroundColour,
                                  bool shouldDrawButtonAsHighlighted,
                                  bool shouldDrawButtonAsDown) override;
        void drawToggleButton(juce::Graphics& g, juce::ToggleButton& button,
                              bool shouldDrawButtonAsHighlighted,
                              bool shouldDrawButtonAsDown) override;
        void drawComboBox(juce::Graphics& g, int width, int height, bool isButtonDown,
                          int buttonX, int buttonY, int buttonW, int buttonH,
                          juce::ComboBox& box) override;
    };

    class TutorialView : public juce::Component {
    public:
        TutorialView();
    private:
        std::vector<std::unique_ptr<juce::Label>> labels_;
    };

    void timerCallback() override; // 30 Hz: cards, pad dot, status, roll
    // APVTS listener: lock changes disable/enable the REGEN buttons
    // immediately (via the message thread); X slot changes refresh the
    // X ASSIGN button texts.
    void parameterChanged(const juce::String& parameterID, float newValue) override;
    void refreshCards();
    void setParamValue(const char* paramId, float value);
    float getParamValue(const char* paramId) const;
    void setView(View view);
    void setShowingTutorial(bool show);
    void exportMidi(); // Bundle/Split popup (Standalone) or AUv3 note
    void updateTagBarText();
    // v7: open the key picker (hides the tag dropdown; the picker
    // highlights the current key) and refresh the key button's text
    // from the resolved generation settings ("KEY  C minor  v").
    void showKeyPicker();
    void updateKeyButtonText();
    // Sync REGEN enabled states (layer bar + piano roll) from the lock
    // parameters: a locked lane's REGEN is disabled and dimmed.
    void updateLockStates();
#if JUCE_IOS
    // iOS only (v5): attach the native UIDragInteraction to the
    // editor's UIView once its peer exists. Called from the timer
    // (30 Hz) until it succeeds — the peer only appears once the host
    // shows the editor. No-op on desktop/Linux, where the JUCE drag
    // path is used instead.
    void attachNativeDragIfNeeded();
    bool nativeDragAttached_ = false;
#endif

    SproutAudioProcessor& processor_;

    SproutLookAndFeel lookAndFeel_; // declared first: destroyed last
    TutorialView tutorialView_;
    TagDropdown tagDropdown_;
    KeyPickerOverlay keyPicker_;
    View currentView_ = View::Sound;

    juce::Label titleLabel_;
    juce::Label subtitleLabel_;
    juce::Label statusLabel_;
    juce::ToggleButton tutorialButton_;

    juce::TextButton tagBarButton_; // the always-visible tag prompt
    juce::TextButton sproutButton_;

    juce::TextButton ideaPrevButton_;
    juce::TextButton ideaNextButton_;
    juce::Label ideaNameLabel_;
    std::array<IdeaCard, 8> ideaCards_;

    juce::Label padLabel_;
    XyPad xyPad_;
    IdeaPatternView patternView_;
    XAssignRow xAssignRow_;

    LayerBar layerBar_;

    // Bottom bar.
    juce::TextButton exportButton_;
    juce::Label exportHintLabel_;
    juce::ToggleButton playButton_; // internal preview transport (host play overrides)
    juce::Label standaloneSilentLabel_; // transport hint under PLAY/SOUNDS
    juce::ToggleButton soundsButton_; // built-in preview sounds ON/OFF (MIDI always flows)
    std::array<juce::ToggleButton, 2> viewButtons_; // Sound / Roll
    juce::TextButton keyButton_; // v7: "KEY  C minor  v" — a real button, opens the key picker
    juce::TextButton barsButton_; // "4 BAR" / "8 BAR"

    // Piano-roll view.
    juce::Label pianoTitleLabel_;
    juce::Label pianoHintLabel_;
    std::array<juce::ToggleButton, 3> pianoLayerTabs_;
    juce::TextButton pianoTransposePrev_;
    juce::TextButton pianoTransposeNext_;
    juce::Label pianoTransposeLabel_;
    juce::TextButton pianoRegenButton_;
    PianoRoll pianoRoll_;
    int pianoLayer_ = 1;

    std::shared_ptr<const sprout::Generation> generation_;
    int lastSelectedIdea_ = -1;
    juce::String lastKeyButtonText_; // v7: avoids re-setting the key button text every tick

    using SliderAttachment = juce::AudioProcessorValueTreeState::SliderAttachment;
    using ButtonAttachment = juce::AudioProcessorValueTreeState::ButtonAttachment;

    std::array<std::unique_ptr<ButtonAttachment>, 3> layerPowerAttachments_;
    std::array<std::unique_ptr<SliderAttachment>, 3> layerVelocityAttachments_;
    std::array<std::unique_ptr<ButtonAttachment>, 3> layerLockAttachments_;
    std::unique_ptr<ButtonAttachment> soundsAttachment_;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR(SproutEditor)
};
