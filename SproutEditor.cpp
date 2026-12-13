// SproutEditor.cpp - Spawn-style look and layout, v3.
// See SproutEditor.h for the layout. The TUTORIAL button opens a
// tutorial view ("HOW TO DIAL IN THE SOUND"); it never touches a
// parameter. MIDI out first; built-in sounds are a toggleable preview.
// no audio FX panel - the X/Y pad's X axis drives three assignable
// MIDI CCs (X ASSIGN row).

#include "SproutEditor.h"
#include "EditorLayout.h"
#include "MidiDrag.h"
#include "PluginParameters.h"
#include "SproutAudioProcessor.h"

#if JUCE_IOS
#include "MidiDragIOS.h"
#endif

#include <algorithm>
#include <cmath>
#include <random>

using namespace sprout;

namespace {

constexpr int kEditorWidth = sprout::layout::kEditorWidth;
constexpr int kEditorHeight = sprout::layout::kEditorHeight;

// v2 palette: dark interface, warm yellow -> orange -> red gradient
// accent, per-layer colours (melody yellow, chords orange, bass pink).
const juce::Colour kBackground(0xff0b0b10);
const juce::Colour kBackgroundGlow(0xff3a240c);
const juce::Colour kPanel(0xff181821);
const juce::Colour kPanelEdge(0xff3a3a4a);
const juce::Colour kText(0xfff2f4f8);
const juce::Colour kTextDim(0xff9ea0ac);
const juce::Colour kTextFaint(0xff6e707e);
const juce::Colour kWarmHi(0xfffacc15);  // yellow
const juce::Colour kWarmMid(0xfff97316); // orange
const juce::Colour kWarmLo(0xffef4444);  // red
const juce::Colour kMelody(0xfff7c948);  // melody (yellow)
const juce::Colour kChord(0xffff7a29);   // chords (orange)
const juce::Colour kBass(0xffe83e8c);    // bass (pink)
const juce::Colour kSelectedCard(0xff34281a);
const juce::Colour kTrack(0x1fffffff);

const juce::Colour kLayerColours[3] = {kChord, kMelody, kBass};
const char* kLayerNames[3] = {"CHORDS", "MELODY", "BASS"};
const char* kLayerOnParams[3] = {Param::kChordsOn, Param::kMelodyOn, Param::kBassOn};
const char* kLayerTransposeParams[3] = {Param::kChordsTranspose,
                                        Param::kMelodyTranspose,
                                        Param::kBassTranspose};
const char* kLayerVelTrimParams[3] = {Param::kChordsVelTrim, Param::kMelodyVelTrim,
                                      Param::kBassVelTrim};
const char* kLayerLockParams[3] = {Param::kChordsLock, Param::kMelodyLock,
                                   Param::kBassLock};

void setParam(juce::AudioProcessorValueTreeState& apvts, const char* paramId,
              float value) {
    if (auto* param = apvts.getParameter(paramId))
        param->setValueNotifyingHost(param->convertTo0to1(value));
}

float getParam(juce::AudioProcessorValueTreeState& apvts, const char* paramId) {
    if (auto* value = apvts.getRawParameterValue(paramId))
        return value->load();
    return 0.0f;
}

void setupLabel(juce::Label& label, const juce::String& text, float size,
                bool bold, const juce::Colour& colour,
                juce::Justification justification) {
    label.setText(text, juce::dontSendNotification);
    label.setFont(juce::Font(juce::FontOptions(size).withStyle(bold ? "Bold" : "Regular")));
    label.setColour(juce::Label::textColourId, colour);
    label.setJustificationType(justification);
}

struct TutorialSection {
    const char* heading;
    const char* body;
};

// Same strings as the tutorial preview (draw_sprout_ui.py).
// v5: the bodies are trimmed and the spacing tightened (heading gap
// 22 -> 18, inter-section gap 14 -> 10) so all 8 sections fit the
// 580 px tutorial view — v4's section 7 body ran past the bottom of
// the view (its last line was cut off in the preview too).
const TutorialSection kTutorialSections[] = {
    {"1  PICK YOUR TAGS",
     "Tap the tag bar at the top. Pick a genre and a mood. Tap KEY in "
     "the bottom bar to pick a key."},
    {"2  HIT SPROUT",
     "The big button makes 8 ideas: chords, melody and bass, all from one seed. "
     "Tap the arrows or a mini-card to flip between them."},
    {"3  THE MIDI SECTION",
     "The big pattern in the middle is the selected idea - chords in orange, melody "
     "in yellow, bass in pink. The white playhead sweeps across it while it plays."},
    {"4  THE X/Y PAD",
     "Drag the white dot. Up and down shifts the whole loop in pitch, up to 12 "
     "semitones. Left and right is the CC morph - see X ASSIGN below."},
    {"5  X ASSIGN",
     "The X axis drives three MIDI CCs: CC74 (filter cutoff), CC71 (resonance), "
     "CC11 (expression). Tap a slot to step its CC through the common ones (74, 71, "
     "11, 1, 7, 10, 91, 93, 94, 95, 21, 22, 23, Off)."},
    {"6  LAYERS - REGEN & LOCK",
     "Each lane has its own row: power mutes it, S solos it, trim scales its "
     "velocity. REGEN re-rolls just that lane; LOCK freezes it. Lock guards "
     "regeneration only - flipping between ideas still switches all lanes - and "
     "locks survive closing the plugin. A locked lane keeps its old key - "
     "unlock it to re-key it."},
    {"7  PIANO ROLL & EXPORT",
     "Tap the bars icon. Drag notes to move them, drag their ends to resize, "
     "double-click adds or deletes - snapped to the scale. 4/8 BAR grows or shrinks "
     "the loop. MIDI button: Bundle is one .mid file, Split is three - the guaranteed "
     "way to play an idea with your own keyboard sounds."},
    {"8  MIDI OUT, SOUNDS & DRAG",
     "Sprout sends MIDI out: chords ch 1, melody ch 2, bass ch 3. "
     "StudioPort MIDI out is coming - Sprout is ready. For now use the "
     "MIDI file if not. SOUNDS OFF silences the built-in preview only; MIDI "
     "keeps flowing. PLAY previews on its own clock; host play overrides it. "
     "Drag-out is also untested inside StudioPort."},
};

} // namespace

// ---------------------------------------------------------------------------
// IdeaCard
// ---------------------------------------------------------------------------

SproutEditor::IdeaCard::IdeaCard() {
    setOpaque(false);
}

void SproutEditor::IdeaCard::setData(const Idea* idea, const juce::String& name,
                                     double loopBeats, int index, bool selected,
                                     double loopPos, bool playing) {
    idea_ = idea;
    name_ = name;
    loopBeats_ = loopBeats;
    index_ = index;
    selected_ = selected;
    loopPos_ = loopPos;
    playing_ = playing;
    repaint();
}

void SproutEditor::IdeaCard::setPlayhead(double loopPos, bool playing) {
    if (loopPos_ == loopPos && playing_ == playing)
        return;
    loopPos_ = loopPos;
    playing_ = playing;
    repaint();
}

void SproutEditor::IdeaCard::mouseUp(const juce::MouseEvent& event) {
    juce::ignoreUnused(event);
    if (onSelect)
        onSelect(index_);
}

void SproutEditor::IdeaCard::paint(juce::Graphics& g) {
    auto bounds = getLocalBounds().toFloat();
    if (selected_) {
        juce::ColourGradient border(kWarmHi, bounds.getX(), bounds.getY(),
                                    kWarmLo, bounds.getRight(), bounds.getBottom(),
                                    false);
        g.setGradientFill(border);
        g.fillRoundedRectangle(bounds, 8.0f);
        g.setColour(kSelectedCard);
        g.fillRoundedRectangle(bounds.reduced(1.5f), 7.0f);
    } else {
        g.setColour(kPanel);
        g.fillRoundedRectangle(bounds, 8.0f);
        g.setColour(kPanelEdge);
        g.drawRoundedRectangle(bounds, 8.0f, 1.0f);
    }

    if (idea_ == nullptr)
        return;

    // Mini piano-roll strips.
    const float left = 6.0f, right = bounds.getWidth() - 6.0f;
    const float top = 4.0f, bottom = bounds.getHeight() - 14.0f;
    const float plotW = right - left, plotH = bottom - top;
    const auto pitchToY = [&](int pitch) {
        const float p = std::max(36.0f, std::min(96.0f, static_cast<float>(pitch)));
        return top + (1.0f - (p - 36.0f) / 60.0f) * plotH;
    };
    const auto beatToX = [&](double beat) {
        return left + static_cast<float>(beat / loopBeats_) * plotW;
    };

    const auto drawNotes = [&](const std::vector<Note>& notes, juce::Colour colour,
                               float height) {
        g.setColour(colour);
        for (const auto& n : notes) {
            const float x = beatToX(n.startBeats);
            const float w = std::max(2.0f, static_cast<float>(n.lengthBeats / loopBeats_) * plotW);
            const float y = pitchToY(n.pitch);
            g.fillRoundedRectangle(juce::Rectangle<float>(x, y - height * 0.5f, w, height), 1.5f);
        }
    };
    drawNotes(idea_->chords.notes, kChord.withAlpha(0.8f), 3.0f);
    drawNotes(idea_->bass.notes, kBass.withAlpha(0.9f), 3.0f);
    drawNotes(idea_->melody.notes, kMelody, 3.0f);

    if (selected_ && playing_) {
        const float x = beatToX(loopPos_);
        g.setColour(juce::Colour(0xffffffff));
        g.drawLine(x, top, x, bottom, 1.0f);
    }

    // Idea name at the bottom.
    g.setColour(selected_ ? kText : kTextDim);
    g.setFont(juce::Font(juce::FontOptions(8.0f)));
    g.drawText(name_, juce::Rectangle<float>(6.0f, bounds.getHeight() - 13.0f,
                                             bounds.getWidth() - 12.0f, 11.0f),
               juce::Justification::left);
}

// ---------------------------------------------------------------------------
// XyPad
// ---------------------------------------------------------------------------

SproutEditor::XyPad::XyPad() {
    setOpaque(false);
}

void SproutEditor::XyPad::setPosition(float x, float y) {
    x = std::max(0.0f, std::min(1.0f, x));
    y = std::max(0.0f, std::min(1.0f, y));
    if (x_ == x && y_ == y)
        return;
    x_ = x;
    y_ = y;
    repaint();
}

void SproutEditor::XyPad::updateFromEvent(const juce::MouseEvent& event) {
    // The dot is inset by its radius so it never clips at the edges;
    // map the pointer through the same inset range.
    const float dotR = 9.0f;
    const float x = std::max(0.0f, std::min(1.0f,
        (static_cast<float>(event.position.x) - dotR)
            / (static_cast<float>(getWidth()) - 2.0f * dotR)));
    const float y = std::max(0.0f, std::min(1.0f,
        (static_cast<float>(event.position.y) - dotR)
            / (static_cast<float>(getHeight()) - 2.0f * dotR)));
    x_ = x;
    y_ = y;
    repaint();
    if (onChange)
        onChange(x_, y_);
}

void SproutEditor::XyPad::mouseDown(const juce::MouseEvent& event) { updateFromEvent(event); }
void SproutEditor::XyPad::mouseDrag(const juce::MouseEvent& event) { updateFromEvent(event); }

void SproutEditor::XyPad::paint(juce::Graphics& g) {
    auto bounds = getLocalBounds().toFloat();
    g.setColour(juce::Colour(0xff101016));
    g.fillRoundedRectangle(bounds, 16.0f);
    g.setColour(kPanelEdge);
    g.drawRoundedRectangle(bounds, 16.0f, 1.0f);

    const float cx = bounds.getWidth() * 0.5f;
    const float cy = bounds.getHeight() * 0.5f;

    // Crosshairs: centre = no transpose, no morph.
    g.setColour(juce::Colour(0x14ffffff));
    g.drawLine(cx, 8.0f, cx, bounds.getHeight() - 8.0f, 1.0f);
    g.drawLine(8.0f, cy, bounds.getWidth() - 8.0f, cy, 1.0f);

    // Warm concentric rings (yellow, orange, red), like Spawn's strip.
    const float rx = bounds.getWidth() * 0.27f;
    const float ry = bounds.getHeight() * 0.36f;
    const juce::Colour ringColours[3] = {kWarmHi, kWarmMid, kWarmLo};
    for (int i = 0; i < 3; ++i) {
        const float scale = 1.0f - static_cast<float>(i) * 0.26f;
        g.setColour(ringColours[i]);
        g.drawEllipse(cx - rx * scale, cy - ry * scale, rx * scale * 2.0f,
                      ry * scale * 2.0f, 2.0f);
    }

    // Corner labels.
    g.setColour(kTextDim);
    g.setFont(juce::Font(juce::FontOptions(11.0f)));
    g.drawText("X = CC morph", juce::Rectangle<float>(14.0f, 8.0f, 120.0f, 14.0f),
               juce::Justification::left);
    g.drawText("Y = pitch  +/-12", juce::Rectangle<float>(14.0f, 24.0f, 120.0f, 14.0f),
               juce::Justification::left);

    // White dot, inset by its radius so it never clips at the edges.
    const float dotR = 9.0f;
    const float dx = dotR + x_ * (bounds.getWidth() - 2.0f * dotR);
    const float dy = dotR + y_ * (bounds.getHeight() - 2.0f * dotR);
    g.setColour(juce::Colour(0xffffffff));
    g.fillEllipse(dx - dotR, dy - dotR, dotR * 2.0f, dotR * 2.0f);
    g.setColour(juce::Colour(0xff14141a));
    g.drawEllipse(dx - dotR, dy - dotR, dotR * 2.0f, dotR * 2.0f, 2.0f);
}

// ---------------------------------------------------------------------------
// IdeaPatternView — the MIDI centrepiece
// ---------------------------------------------------------------------------

SproutEditor::IdeaPatternView::IdeaPatternView(SproutAudioProcessor& processor)
    : processor_(processor) {
    setOpaque(false);
}

juce::Rectangle<int> SproutEditor::IdeaPatternView::getDragHandleBounds() const {
    return juce::Rectangle<int>(layout::kDragHandle.x, layout::kDragHandle.y,
                                layout::kDragHandle.w, layout::kDragHandle.h);
}

float SproutEditor::IdeaPatternView::laneHeight() const {
    return (static_cast<float>(getHeight()) - layout::kPatternLanesTop
            - layout::kPatternLanesBottomPad - 2.0f * 10.0f) / 3.0f;
}

float SproutEditor::IdeaPatternView::laneTop(int layer) const {
    return static_cast<float>(layout::kPatternLanesTop)
        + static_cast<float>(layer) * (laneHeight() + 10.0f);
}

juce::Rectangle<float> SproutEditor::IdeaPatternView::getLaneBounds(int layer) const {
    if (layer < 0 || layer > 2)
        return {};
    const float pad = 14.0f;
    const float labelW = 64.0f;
    return juce::Rectangle<float>(pad + labelW, laneTop(layer),
                                  static_cast<float>(getWidth()) - (pad + labelW) - pad,
                                  laneHeight());
}

int SproutEditor::IdeaPatternView::dragLayerAtPoint(juce::Point<float> point) const {
    if (getDragHandleBounds().toFloat().contains(point))
        return sprout::kDragBundle;
    for (int layer = 0; layer < 3; ++layer)
        if (getLaneBounds(layer).contains(point))
            return layer;
    return sprout::kDragNoLayer;
}

void SproutEditor::IdeaPatternView::mouseDown(const juce::MouseEvent& event) {
    dragLayer_ = dragLayerAtPoint(event.position);
    dragStarted_ = false;
}

void SproutEditor::IdeaPatternView::mouseDrag(const juce::MouseEvent& event) {
    juce::ignoreUnused(event);
    if (dragLayer_ == sprout::kDragNoLayer || dragStarted_)
        return;
#if JUCE_IOS
    // On iOS the native UIDragInteraction attached to the editor's
    // UIView owns the drag gesture — JUCE has no drag-out on iOS
    // (performExternalDragDropOfFiles is a stub there), so nothing
    // starts here. The interaction's delegate writes the temp .mid at
    // drag start and deletes it at session end.
    return;
#else
    // Write the temp file on the first drag movement (a tap writes
    // nothing). The file is byte-identical to an export (same writers).
    dragFile_ = processor_.prepareDragMidiFile(dragLayer_);
    if (dragFile_ == juce::File{}) {
        dragLayer_ = sprout::kDragNoLayer;
        return;
    }
    // No peer (headless test / editor not on screen) = no OS drag
    // possible: clean up now instead of leaking the temp file.
    auto* topLevel = getTopLevelComponent();
    if (topLevel == nullptr || topLevel->getPeer() == nullptr) {
        sprout::deleteDragMidiFile(dragFile_);
        dragFile_ = juce::File{};
        dragLayer_ = sprout::kDragNoLayer;
        return;
    }
    dragStarted_ = true;
    juce::StringArray files;
    files.add(dragFile_.getFullPathName());
    // The completion callback owns the cleanup (drop or cancel). It
    // captures the file by value, never `this` — safe if the editor
    // goes away mid-drag — and clears the flag through a SafePointer.
    const juce::File fileToDelete = dragFile_;
    juce::Component::SafePointer<IdeaPatternView> safe(this);
    const bool started = juce::DragAndDropContainer::performExternalDragDropOfFiles(
        files, false, this,
        [fileToDelete, safe] {
            sprout::deleteDragMidiFile(fileToDelete);
            if (safe != nullptr)
                safe->dragStarted_ = false;
        });
    if (!started) {
        // The OS refused the drag: clean up now.
        sprout::deleteDragMidiFile(dragFile_);
        dragFile_ = juce::File{};
        dragStarted_ = false;
    }
    dragLayer_ = sprout::kDragNoLayer; // the OS owns the drag now
#endif
}

void SproutEditor::IdeaPatternView::mouseUp(const juce::MouseEvent& event) {
    juce::ignoreUnused(event);
    // A tap (no drag) leaves nothing behind: the temp file is only
    // written on the first mouseDrag. If a drag started, the OS owns
    // it and the completion callback cleans up.
    dragLayer_ = sprout::kDragNoLayer;
    dragStarted_ = false;
}

void SproutEditor::IdeaPatternView::paint(juce::Graphics& g) {
    auto bounds = getLocalBounds().toFloat();
    g.setColour(juce::Colour(0xff101016));
    g.fillRoundedRectangle(bounds, 16.0f);
    g.setColour(kPanelEdge);
    g.drawRoundedRectangle(bounds, 16.0f, 1.0f);

    // Header strip (52 px): what the drag is for, left; the 44 x 44 px
    // drag handle pill, right (grip dots + "DRAG").
    const juce::String dragLabel = processor_.isStandalone()
        ? "DRAG MIDI" : "DRAG MIDI";
    g.setColour(kTextDim);
    g.setFont(juce::Font(juce::FontOptions(11.0f).withStyle("Bold")));
    g.drawText(dragLabel,
               juce::Rectangle<float>(14.0f, 18.0f, 300.0f, 16.0f),
               juce::Justification::left);
    const auto handle = getDragHandleBounds().toFloat();
    g.setColour(kPanel);
    g.fillRoundedRectangle(handle, 10.0f);
    g.setColour(kPanelEdge);
    g.drawRoundedRectangle(handle, 10.0f, 1.0f);
    // Grip dots: 3 x 3, centred in the top half of the pill.
    g.setColour(kTextDim);
    for (int row = 0; row < 3; ++row)
        for (int col = 0; col < 3; ++col)
            g.fillEllipse(handle.getX() + 14.0f + static_cast<float>(col) * 8.0f - 2.0f,
                          handle.getY() + 10.0f + static_cast<float>(row) * 7.0f - 2.0f,
                          4.0f, 4.0f);
    g.setFont(juce::Font(juce::FontOptions(8.0f).withStyle("Bold")));
    g.drawText("DRAG",
               juce::Rectangle<float>(handle.getX(), handle.getY() + 30.0f,
                                      handle.getWidth(), 10.0f),
               juce::Justification::centred);
    // Faint divider under the header strip.
    g.setColour(kPanelEdge.withAlpha(0.6f));
    g.drawLine(14.0f, 52.0f, bounds.getWidth() - 14.0f, 52.0f, 1.0f);

    auto gen = processor_.getGeneration();
    const int idea = processor_.getCurrentIdea();
    if (!gen || idea < 0 || idea >= Generation::kNumIdeas)
        return;

    const Idea& current = gen->ideas[static_cast<size_t>(idea)];
    const double loopBeats = loopLengthBeats(gen->settings);
    const Layer* layers[3] = {&current.chords, &current.melody, &current.bass};
    const juce::Colour colours[3] = {kChord, kMelody, kBass};

    // Three lanes: chords / melody / bass, top to bottom, below the
    // header strip (local y 60) to 14 px above the bottom.
    const float pad = 14.0f;
    const float labelW = 64.0f;
    const float laneH = laneHeight();
    const float plotX = pad + labelW;
    const float plotW = bounds.getWidth() - plotX - pad;

    for (int layer = 0; layer < 3; ++layer) {
        const float y = laneTop(layer);
        // Lane label.
        g.setColour(colours[layer]);
        g.setFont(juce::Font(juce::FontOptions(11.0f).withStyle("Bold")));
        g.drawText(kLayerNames[layer],
                   juce::Rectangle<float>(pad, y + laneH * 0.5f - 8.0f, labelW - 8.0f, 16.0f),
                   juce::Justification::left);
        // Lane background.
        g.setColour(juce::Colour(0x14ffffff));
        g.fillRoundedRectangle(juce::Rectangle<float>(plotX, y, plotW, laneH), 6.0f);
        // Note blocks.
        g.setColour(colours[layer]);
        for (const auto& n : layers[layer]->notes) {
            const float x = plotX + static_cast<float>(n.startBeats / loopBeats) * plotW;
            const float w = std::max(3.0f,
                static_cast<float>(n.lengthBeats / loopBeats) * plotW);
            const float p = std::max(36.0f, std::min(96.0f, static_cast<float>(n.pitch)));
            const float ny = y + (1.0f - (p - 36.0f) / 60.0f) * laneH;
            g.fillRoundedRectangle(
                juce::Rectangle<float>(x, ny - 4.0f, w, 8.0f), 2.0f);
        }
    }

    // Large playhead while playing.
    if (processor_.isPlaying()) {
        const float x = plotX + static_cast<float>(
            processor_.getLoopPositionBeats() / loopBeats) * plotW;
        g.setColour(juce::Colour(0xffffffff));
        g.drawLine(x, static_cast<float>(layout::kPatternLanesTop), x,
                   bounds.getHeight() - pad, 2.0f);
    }
}

// ---------------------------------------------------------------------------
// XAssignRow
// ---------------------------------------------------------------------------

SproutEditor::XAssignRow::XAssignRow(SproutAudioProcessor& processor,
                                     juce::AudioProcessorValueTreeState& apvts)
    : processor_(processor), apvts_(apvts) {
    setOpaque(false);
    for (int slot = 0; slot < 3; ++slot) {
        auto& label = slotLabels_[static_cast<size_t>(slot)];
        label.setText("X" + juce::String(slot + 1), juce::dontSendNotification);
        label.setFont(juce::Font(juce::FontOptions(11.0f).withStyle("Bold")));
        label.setColour(juce::Label::textColourId, kTextDim);
        label.setJustificationType(juce::Justification::centredLeft);
        addAndMakeVisible(label);
        // Tap to cycle: each tap steps the slot to the next CC in the
        // cycle list (see CcAssign.h) — no typing, no double-tap, and
        // a 44 px button a finger can actually hit.
        auto& button = slotButtons_[static_cast<size_t>(slot)];
        button.setColour(juce::TextButton::textColourOffId, kText);
        button.onClick = [this, slot] {
            const int current = static_cast<int>(
                getParam(apvts_, Param::kXSlotIds[slot]));
            setParam(apvts_, Param::kXSlotIds[slot],
                     static_cast<float>(nextXAssignCc(current)));
            refresh();
        };
        addAndMakeVisible(button);
    }
    refresh();
}

void SproutEditor::XAssignRow::refresh() {
    for (int slot = 0; slot < 3; ++slot) {
        const int cc = static_cast<int>(getParam(apvts_, Param::kXSlotIds[slot]));
        slotButtons_[static_cast<size_t>(slot)].setButtonText(
            cc < 0 ? "Off" : ("CC" + juce::String(cc)));
    }
}

void SproutEditor::XAssignRow::paint(juce::Graphics& g) {
    auto bounds = getLocalBounds().toFloat();
    g.setColour(kPanel);
    g.fillRoundedRectangle(bounds, 12.0f);
    g.setColour(kPanelEdge);
    g.drawRoundedRectangle(bounds, 12.0f, 1.0f);
    g.setColour(kTextDim);
    g.setFont(juce::Font(juce::FontOptions(11.0f).withStyle("Bold")));
    g.drawText("X ASSIGN",
               juce::Rectangle<float>(12.0f, 6.0f, 90.0f, 16.0f),
               juce::Justification::left);
    g.setFont(juce::Font(juce::FontOptions(9.0f)));
    g.setColour(kTextFaint);
    g.drawText("tap a slot to change its CC",
               juce::Rectangle<float>(bounds.getWidth() - 172.0f, 8.0f, 160.0f, 14.0f),
               juce::Justification::right);
}

void SproutEditor::XAssignRow::resized() {
    // Three slots across: label + 44 px cycle button each.
    const int slotW = getWidth() / 3;
    for (int slot = 0; slot < 3; ++slot) {
        const int x = slot * slotW;
        slotLabels_[static_cast<size_t>(slot)].setBounds(x + 12, 28, 22, 44);
        slotButtons_[static_cast<size_t>(slot)].setBounds(
            x + 36, 28, slotW - 44, layout::kXAssignButtonHeight);
    }
}

// ---------------------------------------------------------------------------
// PianoRoll
// ---------------------------------------------------------------------------

SproutEditor::PianoRoll::PianoRoll(SproutAudioProcessor& processor)
    : processor_(processor) {
    setOpaque(false);
}

void SproutEditor::PianoRoll::setLayer(int layer) {
    layer_ = std::max(0, std::min(2, layer));
    refresh();
}

void SproutEditor::PianoRoll::refresh() {
    auto gen = processor_.getGeneration();
    const int idea = processor_.getCurrentIdea();
    if (!gen || idea < 0 || idea >= Generation::kNumIdeas) {
        if (!notes_.empty() || selectedIdea_ != -1) {
            notes_.clear();
            selectedIdea_ = -1;
            repaint();
        }
        return;
    }
    const Idea& current = gen->ideas[static_cast<size_t>(idea)];
    const Layer* layers[3] = {&current.chords, &current.melody, &current.bass};
    notes_ = layers[layer_]->notes;
    loopBeats_ = loopLengthBeats(gen->settings);
    selectedIdea_ = idea;
    repaint();
}

float SproutEditor::PianoRoll::xForBeat(double beat) const {
    constexpr float kKeyboardWidth = 64.0f;
    const float gridW = static_cast<float>(getWidth()) - kKeyboardWidth;
    return kKeyboardWidth + static_cast<float>(beat / loopBeats_) * gridW;
}

float SproutEditor::PianoRoll::yForPitch(int pitch) const {
    const float p = std::max(36.0f, std::min(96.0f, static_cast<float>(pitch)));
    return (1.0f - (p - 36.0f) / 60.0f) * static_cast<float>(getHeight());
}

int SproutEditor::PianoRoll::pitchAtY(float y) const {
    const float frac = 1.0f - y / static_cast<float>(getHeight());
    return static_cast<int>(std::round(36.0f + frac * 60.0f));
}

double SproutEditor::PianoRoll::beatAtX(float x) const {
    constexpr float kKeyboardWidth = 64.0f;
    const float gridW = static_cast<float>(getWidth()) - kKeyboardWidth;
    const double beat = (static_cast<double>(x) - kKeyboardWidth)
        / static_cast<double>(gridW) * loopBeats_;
    return std::max(0.0, std::min(loopBeats_, beat));
}

int SproutEditor::PianoRoll::noteAtPoint(juce::Point<float> p, bool& nearRightEdge) const {
    nearRightEdge = false;
    const float h = static_cast<float>(getHeight()) / 60.0f;
    // Topmost note wins: iterate from the end (later notes draw last).
    for (int i = static_cast<int>(notes_.size()) - 1; i >= 0; --i) {
        const auto& n = notes_[static_cast<size_t>(i)];
        const float x = xForBeat(n.startBeats);
        const float w = std::max(4.0f, static_cast<float>(xForBeat(n.startBeats + n.lengthBeats) - x));
        const float y = yForPitch(n.pitch);
        if (p.x >= x && p.x <= x + w && p.y >= y - h * 0.5f && p.y <= y + h * 0.5f) {
            // 10 px resize grab zone at the note's right edge (v4: the
            // old 6 px zone was too small to hit with a finger).
            nearRightEdge = (p.x >= x + w - 10.0f);
            return i;
        }
    }
    return -1;
}

void SproutEditor::PianoRoll::paint(juce::Graphics& g) {
    auto bounds = getLocalBounds().toFloat();
    g.setColour(juce::Colour(0xff101016));
    g.fillRoundedRectangle(bounds, 12.0f);
    g.setColour(kPanelEdge);
    g.drawRoundedRectangle(bounds, 12.0f, 1.0f);

    constexpr float kKeyboardWidth = 64.0f;
    const float gridRight = bounds.getWidth();
    const float noteH = bounds.getHeight() / 60.0f;

    // Keyboard strip: white keys full width, black keys shorter.
    for (int midi = 36; midi < 96; ++midi) {
        const bool black = (midi % 12) == 1 || (midi % 12) == 3
            || (midi % 12) == 6 || (midi % 12) == 8 || (midi % 12) == 10;
        const float y = yForPitch(midi);
        if (black) {
            g.setColour(juce::Colour(0xff121218));
            g.fillRect(0.0f, y - noteH * 0.5f, 44.0f, noteH);
        } else {
            g.setColour(juce::Colour(0xffe8e8ec));
            g.fillRect(0.0f, y - noteH * 0.5f, kKeyboardWidth, noteH);
            g.setColour(juce::Colour(0xff78787e));
            g.drawLine(0.0f, y + noteH * 0.5f, kKeyboardWidth, y + noteH * 0.5f, 0.5f);
        }
    }

    // Grid: vertical lines per beat (stronger per bar), horizontal per octave.
    const int numBeats = static_cast<int>(loopBeats_);
    for (int beat = 0; beat <= numBeats; ++beat) {
        const float x = xForBeat(static_cast<double>(beat));
        const bool barLine = (beat % 4 == 0);
        g.setColour(barLine ? kPanelEdge : juce::Colour(0xff24242e));
        g.drawLine(x, 0.0f, x, bounds.getHeight(), barLine ? 1.0f : 0.5f);
    }
    for (int octave = 0; octave <= 5; ++octave) {
        const float y = yForPitch(36 + octave * 12);
        g.setColour(juce::Colour(0xff24242e));
        g.drawLine(kKeyboardWidth, y, gridRight, y, 0.5f);
    }

    // Notes in the layer colour; the drag preview draws on top.
    const juce::Colour colour = kLayerColours[layer_];
    g.setColour(colour);
    for (size_t i = 0; i < notes_.size(); ++i) {
        if (dragMode_ != DragMode::None && static_cast<int>(i) == dragIndex_)
            continue; // the preview replaces it below
        const auto& n = notes_[i];
        const float x = xForBeat(n.startBeats);
        const float w = std::max(4.0f, xForBeat(n.startBeats + n.lengthBeats) - x);
        const float y = yForPitch(n.pitch);
        g.fillRoundedRectangle(juce::Rectangle<float>(x + 1.0f, y - noteH * 0.5f + 1.0f,
                                                      w - 2.0f, noteH - 2.0f), 3.0f);
    }
    if (dragMode_ != DragMode::None && dragIndex_ >= 0) {
        const auto& n = dragPreview_;
        const float x = xForBeat(n.startBeats);
        const float w = std::max(4.0f, xForBeat(n.startBeats + n.lengthBeats) - x);
        const float y = yForPitch(n.pitch);
        g.setColour(colour.withAlpha(0.6f));
        g.fillRoundedRectangle(juce::Rectangle<float>(x + 1.0f, y - noteH * 0.5f + 1.0f,
                                                      w - 2.0f, noteH - 2.0f), 3.0f);
        g.setColour(juce::Colour(0xffffffff));
        g.drawRoundedRectangle(juce::Rectangle<float>(x + 1.0f, y - noteH * 0.5f + 1.0f,
                                                      w - 2.0f, noteH - 2.0f), 3.0f, 1.0f);
    }

    // Playhead (host position) when playing.
    if (processor_.isPlaying()) {
        const float x = xForBeat(processor_.getLoopPositionBeats());
        g.setColour(juce::Colour(0xffffffff));
        g.drawLine(x, 0.0f, x, bounds.getHeight(), 2.0f);
    }
}

void SproutEditor::PianoRoll::mouseDown(const juce::MouseEvent& event) {
    bool nearRight = false;
    const int index = noteAtPoint(event.position, nearRight);
    dragMode_ = DragMode::None;
    dragIndex_ = -1;
    dragChanged_ = false;
    if (index < 0)
        return;
    dragIndex_ = index;
    dragOriginal_ = notes_[static_cast<size_t>(index)];
    dragPreview_ = dragOriginal_;
    // Grab offset: where inside the note the drag started, in beats.
    dragGrabOffset_ = beatAtX(event.position.x) - dragOriginal_.startBeats;
    dragMode_ = nearRight ? DragMode::Resize : DragMode::Move;
}

void SproutEditor::PianoRoll::mouseDrag(const juce::MouseEvent& event) {
    if (dragMode_ == DragMode::None || dragIndex_ < 0)
        return;
    auto gen = processor_.getGeneration();
    if (!gen)
        return;
    const int rootPc = gen->settings.rootPc;
    const int scale = gen->settings.scale;

    if (dragMode_ == DragMode::Move) {
        const int pitch = snapPitchToScale(pitchAtY(event.position.y), rootPc, scale);
        double start = snapBeat(beatAtX(event.position.x) - dragGrabOffset_);
        start = std::max(0.0, std::min(loopBeats_ - dragOriginal_.lengthBeats, start));
        if (pitch != dragPreview_.pitch || start != dragPreview_.startBeats) {
            dragPreview_.pitch = pitch;
            dragPreview_.startBeats = start;
            dragChanged_ = true;
            repaint();
        }
    } else { // Resize
        double length = snapBeat(beatAtX(event.position.x) - dragOriginal_.startBeats);
        length = std::max(0.25, std::min(loopBeats_ - dragOriginal_.startBeats, length));
        if (length != dragPreview_.lengthBeats) {
            dragPreview_.lengthBeats = length;
            dragChanged_ = true;
            repaint();
        }
    }
}

void SproutEditor::PianoRoll::mouseUp(const juce::MouseEvent& event) {
    juce::ignoreUnused(event);
    if (dragMode_ == DragMode::None || dragIndex_ < 0 || !dragChanged_) {
        dragMode_ = DragMode::None;
        dragIndex_ = -1;
        return;
    }
    processor_.applyNoteEdit(selectedIdea_, layer_, dragIndex_, dragPreview_);
    dragMode_ = DragMode::None;
    dragIndex_ = -1;
    dragChanged_ = false;
    refresh();
}

void SproutEditor::PianoRoll::mouseDoubleClick(const juce::MouseEvent& event) {
    auto gen = processor_.getGeneration();
    if (!gen || selectedIdea_ < 0)
        return;
    bool nearRight = false;
    const int index = noteAtPoint(event.position, nearRight);
    if (index >= 0) {
        processor_.deleteNoteFromIdea(selectedIdea_, layer_, index);
    } else {
        const int pitch = snapPitchToScale(pitchAtY(event.position.y),
                                           gen->settings.rootPc, gen->settings.scale);
        const double start = snapBeat(beatAtX(event.position.x));
        if (start >= loopBeats_)
            return;
        Note note;
        note.pitch = pitch;
        note.startBeats = start;
        note.lengthBeats = 0.25;
        note.velocity = 90;
        processor_.addNoteToIdea(selectedIdea_, layer_, note);
    }
    refresh();
}

// ---------------------------------------------------------------------------
// TagDropdown
// ---------------------------------------------------------------------------
// Panel at (230, 96, 520, 408). The component itself covers the whole
// editor (transparent); a click outside the panel closes it.

SproutEditor::TagDropdown::TagDropdown(SproutAudioProcessor& processor,
                                       juce::AudioProcessorValueTreeState& apvts,
                                       bool standalone)
    : processor_(processor), apvts_(apvts) {
    setOpaque(false);
    setVisible(false);

    auto addHeading = [this](const juce::String& text, int x, int y) {
        auto label = std::make_unique<juce::Label>();
        setupLabel(*label, text, 11.0f, true, kWarmHi, juce::Justification::left);
        label->setBounds(x, y, 220, 16);
        addAndMakeVisible(label.get());
        headingLabels_.push_back(std::move(label));
    };

    // Genre & Style: radio group, synced from the tag parameter.
    // 40 px rows — a finger can hit them (v3's 26 px rows were not).
    addHeading("GENRE & STYLE", 250, 108);
    for (int i = 0; i < kNumTags; ++i) {
        auto& button = genreButtons_[static_cast<size_t>(i)];
        button.setButtonText(tagName(i));
        button.setRadioGroupId(12);
        const int col = i % 4, row = i / 4;
        button.setBounds(250 + col * 126, 130 + row * 44, 120, 40);
        button.onClick = [this, i] { setParam(apvts_, Param::kTag, static_cast<float>(i)); };
        addAndMakeVisible(button);
    }

    // Mood: radio group, synced from the mood parameter.
    addHeading("MOOD", 250, 226);
    for (int i = 0; i < kNumMoods; ++i) {
        auto& button = moodButtons_[static_cast<size_t>(i)];
        button.setButtonText(moodName(i));
        button.setRadioGroupId(13);
        const int col = i % 4, row = i / 4;
        button.setBounds(250 + col * 126, 248 + row * 44, 120, 40);
        button.onClick = [this, i] { setParam(apvts_, Param::kMood, static_cast<float>(i)); };
        addAndMakeVisible(button);
    }

    // Key & Scale: OFF by default behind a toggle, at the bottom.
    keyScaleToggle_.setButtonText("Key & Scale");
    keyScaleToggle_.setBounds(250, 340, 140, 40);
    addAndMakeVisible(keyScaleToggle_);
    for (int i = 0; i < 12; ++i)
        keyBox_.addItem(keyName(i), i + 1);
    keyBox_.setBounds(400, 340, 84, 40);
    addAndMakeVisible(keyBox_);
    scaleBox_.addItem("Minor", 1);
    scaleBox_.addItem("Major", 2);
    scaleBox_.setBounds(494, 340, 96, 40);
    addAndMakeVisible(scaleBox_);

    // Setup sliders: density / swing (+ BPM in Standalone).
    // The range is set to the parameter's own range (the attachment
    // would overwrite it anyway — see the v4 audit in the README —
    // but the slider shows the right numbers from the start).
    auto setupRowSlider = [](juce::Slider& slider, int y, double maxValue) {
        slider.setSliderStyle(juce::Slider::LinearHorizontal);
        slider.setRange(0.0, maxValue, 0.5);
        slider.setTextBoxStyle(juce::Slider::TextBoxRight, false, 48, 28);
        slider.setBounds(340, y, 220, 36);
    };
    addHeading("DENSITY", 250, 394);
    setupRowSlider(densitySlider_, 390, 100.0);
    addAndMakeVisible(densitySlider_);
    addHeading("SWING", 250, 432);
    setupRowSlider(swingSlider_, 428, 75.0);
    addAndMakeVisible(swingSlider_);
    if (standalone) {
        addHeading("BPM", 250, 470);
        bpmSlider_.setSliderStyle(juce::Slider::LinearHorizontal);
        bpmSlider_.setRange(60.0, 180.0, 0.5);
        bpmSlider_.setTextBoxStyle(juce::Slider::TextBoxRight, false, 48, 28);
        bpmSlider_.setBounds(340, 466, 220, 36);
        addAndMakeVisible(bpmSlider_);
    }

    keyScaleAttachment_ = std::make_unique<ButtonAttachment>(
        apvts_, Param::kKeyScaleOn, keyScaleToggle_);
    keyAttachment_ = std::make_unique<ComboAttachment>(apvts_, Param::kKey, keyBox_);
    scaleAttachment_ = std::make_unique<ComboAttachment>(apvts_, Param::kScale, scaleBox_);
    densityAttachment_ = std::make_unique<SliderAttachment>(
        apvts_, Param::kDensity, densitySlider_);
    swingAttachment_ = std::make_unique<SliderAttachment>(
        apvts_, Param::kSwing, swingSlider_);
    if (standalone)
        bpmAttachment_ = std::make_unique<SliderAttachment>(
            apvts_, Param::kBpm, bpmSlider_);
}

void SproutEditor::TagDropdown::paint(juce::Graphics& g) {
    // Dim the editor behind the panel.
    g.setColour(juce::Colour(0x66000000));
    g.fillAll();
    juce::Rectangle<float> panel(230.0f, 96.0f, 520.0f, 408.0f);
    g.setColour(kPanel);
    g.fillRoundedRectangle(panel, 16.0f);
    g.setColour(kPanelEdge);
    g.drawRoundedRectangle(panel, 16.0f, 1.0f);
}

void SproutEditor::TagDropdown::mouseDown(const juce::MouseEvent& event) {
    juce::Rectangle<float> panel(230.0f, 96.0f, 520.0f, 408.0f);
    if (!panel.contains(event.position) && onClose)
        onClose();
}

void SproutEditor::TagDropdown::refresh() {
    const int tag = static_cast<int>(getParam(apvts_, Param::kTag));
    for (int i = 0; i < kNumTags; ++i)
        genreButtons_[static_cast<size_t>(i)].setToggleState(
            i == tag, juce::dontSendNotification);
    const int mood = static_cast<int>(getParam(apvts_, Param::kMood));
    for (int i = 0; i < kNumMoods; ++i)
        moodButtons_[static_cast<size_t>(i)].setToggleState(
            i == mood, juce::dontSendNotification);
    const bool keyScaleOn = getParam(apvts_, Param::kKeyScaleOn) > 0.5f;
    keyBox_.setEnabled(keyScaleOn);
    scaleBox_.setEnabled(keyScaleOn);
}

// ---------------------------------------------------------------------------
// KeyPickerOverlay (v7)
// ---------------------------------------------------------------------------
// Panel at (230, 150, 520, 412). The component itself covers the whole
// editor (transparent); a click outside the panel closes it.

namespace {
// Panel geometry, shared by paint() and mouseDown().
const juce::Rectangle<float> kKeyPickerPanel(230.0f, 150.0f, 520.0f, 412.0f);
} // namespace

SproutEditor::KeyPickerOverlay::KeyPickerOverlay() {
    setOpaque(false);
    setVisible(false);
    // 24 entries, row-major: major/minor paired per key
    // (C major, C minor, C# major, C# minor, ... B major, B minor).
    // 4 columns x 6 rows of 114 x 44 buttons.
    for (int i = 0; i < 24; ++i) {
        const int key = i / 2;
        const int scale = (i % 2 == 0) ? kScaleMajor : kScaleMinor;
        auto button = std::make_unique<juce::ToggleButton>();
        button->setButtonText(juce::String(keyName(key)) + " "
                              + scaleName(scale));
        const int col = i % 4, row = i / 4;
        button->setBounds(250 + col * 122, 214 + row * 48, 114, 44);
        button->onClick = [this, key, scale] {
            if (onPick)
                onPick(key, scale);
        };
        addAndMakeVisible(button.get());
        keyButtons_[static_cast<size_t>(i)] = std::move(button);
    }
    randomButton_.setButtonText("Random key  -  new key every SPROUT");
    randomButton_.setBounds(250, 510, 480, 44);
    randomButton_.onClick = [this] {
        if (onRandom)
            onRandom();
    };
    addAndMakeVisible(randomButton_);
    closeButton_.setButtonText("X");
    closeButton_.setBounds(686, 162, 44, 44);
    closeButton_.onClick = [this] {
        if (onClose)
            onClose();
    };
    addAndMakeVisible(closeButton_);
}

void SproutEditor::KeyPickerOverlay::paint(juce::Graphics& g) {
    // Dim the editor behind the panel.
    g.setColour(juce::Colour(0x66000000));
    g.fillAll();
    g.setColour(kPanel);
    g.fillRoundedRectangle(kKeyPickerPanel, 16.0f);
    g.setColour(kPanelEdge);
    g.drawRoundedRectangle(kKeyPickerPanel, 16.0f, 1.0f);
    g.setColour(kWarmHi);
    g.setFont(juce::Font(juce::FontOptions(13.0f).withStyle("Bold")));
    g.drawText("KEY", juce::Rectangle<float>(250.0f, 166.0f, 200.0f, 24.0f),
               juce::Justification::left);
    g.setColour(kTextFaint);
    g.setFont(juce::Font(juce::FontOptions(10.0f)));
    g.drawText("tap a key - the ideas re-key right away",
               juce::Rectangle<float>(250.0f, 190.0f, 480.0f, 14.0f),
               juce::Justification::left);
}

void SproutEditor::KeyPickerOverlay::mouseDown(const juce::MouseEvent& event) {
    if (!kKeyPickerPanel.contains(event.position) && onClose)
        onClose();
}

void SproutEditor::KeyPickerOverlay::refresh(int rootPc, int scale, bool keyScaleOn) {
    for (int i = 0; i < 24; ++i) {
        const int key = i / 2;
        const int entryScale = (i % 2 == 0) ? kScaleMajor : kScaleMinor;
        keyButtons_[static_cast<size_t>(i)]->setToggleState(
            keyScaleOn && key == rootPc && entryScale == scale,
            juce::dontSendNotification);
    }
}

// ---------------------------------------------------------------------------
// LayerBar
// ---------------------------------------------------------------------------

SproutEditor::LayerBar::LayerBar(SproutAudioProcessor& processor)
    : processor_(processor) {
    setOpaque(false);
    for (int i = 0; i < 3; ++i) {
        powerButtons_[static_cast<size_t>(i)].getProperties().set("power", true);
        addAndMakeVisible(powerButtons_[static_cast<size_t>(i)]);
        setupLabel(layerNameLabels_[static_cast<size_t>(i)], kLayerNames[i],
                   10.0f, true, kLayerColours[i], juce::Justification::left);
        addAndMakeVisible(layerNameLabels_[static_cast<size_t>(i)]);
        soloButtons_[static_cast<size_t>(i)].setButtonText("S");
        addAndMakeVisible(soloButtons_[static_cast<size_t>(i)]);
        velocitySliders_[static_cast<size_t>(i)].setSliderStyle(
            juce::Slider::LinearHorizontal);
        velocitySliders_[static_cast<size_t>(i)].setRange(0.0, 127.0, 1.0);
        velocitySliders_[static_cast<size_t>(i)].setTextBoxStyle(
            juce::Slider::TextBoxRight, false, 40, 28);
        addAndMakeVisible(velocitySliders_[static_cast<size_t>(i)]);
        regenButtons_[static_cast<size_t>(i)].setButtonText("REGEN");
        regenButtons_[static_cast<size_t>(i)].setColour(
            juce::TextButton::textColourOffId, kLayerColours[i]);
        addAndMakeVisible(regenButtons_[static_cast<size_t>(i)]);
        lockButtons_[static_cast<size_t>(i)].setButtonText("LOCK");
        lockButtons_[static_cast<size_t>(i)].setColour(
            juce::TextButton::textColourOffId, kLayerColours[i]);
        addAndMakeVisible(lockButtons_[static_cast<size_t>(i)]);
    }
}

void SproutEditor::LayerBar::paint(juce::Graphics& g) {
    auto bounds = getLocalBounds().toFloat();
    g.setColour(kPanel);
    g.fillRoundedRectangle(bounds, 12.0f);
    g.setColour(kPanelEdge);
    g.drawRoundedRectangle(bounds, 12.0f, 1.0f);
}

void SproutEditor::LayerBar::resized() {
    // Per group (300 px): name header on top, then a 44 px control
    // row — power 44, solo 44, velocity trim slider 84 (with value
    // box), REGEN 66, LOCK 50. Groups start at 10 / 320 / 630.
    // (REGEN was 54 px and the label truncated to "REG..." in the
    // live screenshot — the button font needs ~46 px for "REGEN"
    // plus JUCE's 4 px insets each side, so 66 px it is; the
    // velocity slider gave up the 12 px.)
    const int controlH = layout::kLayerBarControlHeight;
    for (int i = 0; i < 3; ++i) {
        const int x = 10 + i * (layout::kLayerBarGroupWidth + 10);
        const int cy = 20;
        layerNameLabels_[static_cast<size_t>(i)].setBounds(x, 4, 200, 14);
        powerButtons_[static_cast<size_t>(i)].setBounds(x, cy, 44, controlH);
        soloButtons_[static_cast<size_t>(i)].setBounds(x + 46, cy, 44, controlH);
        velocitySliders_[static_cast<size_t>(i)].setBounds(x + 92, cy, 84, controlH);
        regenButtons_[static_cast<size_t>(i)].setBounds(x + 180, cy, 66, controlH);
        lockButtons_[static_cast<size_t>(i)].setBounds(x + 250, cy, 50, controlH);
    }
}

// ---------------------------------------------------------------------------
// SproutLookAndFeel
// ---------------------------------------------------------------------------

SproutEditor::SproutLookAndFeel::SproutLookAndFeel() {
    setColour(juce::ComboBox::backgroundColourId, juce::Colour(0xff12161d));
    setColour(juce::ComboBox::outlineColourId, kPanelEdge);
    setColour(juce::ComboBox::textColourId, kText);
    setColour(juce::ComboBox::arrowColourId, kTextDim);
    setColour(juce::PopupMenu::backgroundColourId, juce::Colour(0xff0d1117));
    setColour(juce::PopupMenu::textColourId, kText);
    setColour(juce::PopupMenu::highlightedBackgroundColourId, juce::Colour(0xff7c2d12));
    setColour(juce::PopupMenu::highlightedTextColourId, juce::Colour(0xffffffff));
    setColour(juce::Slider::textBoxTextColourId, kText);
    setColour(juce::Slider::textBoxBackgroundColourId, juce::Colour(0xff0b0f14));
    setColour(juce::Slider::textBoxOutlineColourId, kPanelEdge);
    setColour(juce::Slider::textBoxHighlightColourId, kWarmMid);
    setColour(juce::Slider::thumbColourId, kWarmMid);
    setColour(juce::Slider::trackColourId, juce::Colour(0xff3a3f4a));
    setColour(juce::Slider::backgroundColourId, juce::Colour(0xff1a1d24));
    setColour(juce::TextButton::buttonColourId, juce::Colour(0xff1a2130));
    setColour(juce::TextButton::textColourOffId, kText);
}

void SproutEditor::SproutLookAndFeel::drawButtonBackground(
    juce::Graphics& g, juce::Button& button, const juce::Colour& backgroundColour,
    bool shouldDrawButtonAsHighlighted, bool shouldDrawButtonAsDown) {
    juce::ignoreUnused(backgroundColour, shouldDrawButtonAsHighlighted,
                       shouldDrawButtonAsDown);
    auto bounds = button.getLocalBounds().toFloat().reduced(1.0f);
    // A disabled button (a locked lane's REGEN) draws dimmed so the
    // state is visible at a glance, not just unresponsive.
    const bool enabled = button.isEnabled();
    if (button.getName() == "sprout") {
        juce::ColourGradient gradient(kWarmHi, bounds.getX(), bounds.getY(),
                                      kWarmLo, bounds.getRight(), bounds.getY(),
                                      false);
        g.setGradientFill(gradient);
        g.fillRoundedRectangle(bounds, 18.0f);
    } else {
        g.setColour(enabled ? kPanel : juce::Colour(0xff121218));
        g.fillRoundedRectangle(bounds, 10.0f);
        g.setColour(enabled ? kPanelEdge : juce::Colour(0xff2a2a34));
        g.drawRoundedRectangle(bounds, 10.0f, 1.0f);
    }
}

void SproutEditor::SproutLookAndFeel::drawToggleButton(
    juce::Graphics& g, juce::ToggleButton& button,
    bool shouldDrawButtonAsHighlighted, bool shouldDrawButtonAsDown) {
    juce::ignoreUnused(shouldDrawButtonAsHighlighted, shouldDrawButtonAsDown);
    auto bounds = button.getLocalBounds().toFloat().reduced(1.0f);
    const bool isOn = button.getToggleState();

    if (static_cast<bool>(button.getProperties()["power"])) {
        // Circular power button: ring + filled dot when on.
        const auto centre = bounds.getCentre();
        const float r = std::min(bounds.getWidth(), bounds.getHeight()) * 0.5f - 2.0f;
        g.setColour(isOn ? kWarmMid : juce::Colour(0xff5a5a68));
        g.drawEllipse(centre.x - r, centre.y - r, r * 2.0f, r * 2.0f, 2.0f);
        if (isOn) {
            g.setColour(kWarmMid);
            g.fillEllipse(centre.x - r * 0.4f, centre.y - r * 0.4f,
                          r * 0.8f, r * 0.8f);
        }
        return;
    }

    if (isOn) {
        juce::ColourGradient gradient(kWarmHi, bounds.getX(), bounds.getY(),
                                      kWarmMid, bounds.getRight(), bounds.getBottom(),
                                      false);
        g.setGradientFill(gradient);
        g.fillRoundedRectangle(bounds, 10.0f);
        g.setColour(juce::Colour(0xff0b0b10));
    } else {
        g.setColour(kPanel);
        g.fillRoundedRectangle(bounds, 10.0f);
        g.setColour(kPanelEdge);
        g.drawRoundedRectangle(bounds, 10.0f, 1.0f);
        g.setColour(kTextDim);
    }
    g.setFont(juce::Font(juce::FontOptions(12.0f).withStyle("Bold")));
    g.drawText(button.getButtonText(), bounds, juce::Justification::centred);
}

void SproutEditor::SproutLookAndFeel::drawComboBox(
    juce::Graphics& g, int width, int height, bool isButtonDown,
    int buttonX, int buttonY, int buttonW, int buttonH, juce::ComboBox& box) {
    juce::ignoreUnused(isButtonDown, buttonX, buttonY, buttonW, buttonH, box);
    auto bounds = juce::Rectangle<float>(0.0f, 0.0f, static_cast<float>(width),
                                         static_cast<float>(height));
    g.setColour(kPanel);
    g.fillRoundedRectangle(bounds, 10.0f);
    g.setColour(kPanelEdge);
    g.drawRoundedRectangle(bounds, 10.0f, 1.0f);
    // NOTE: the text is drawn by the ComboBox's own internal label - do
    // NOT draw it here too, or the text renders twice.
    juce::Path arrow;
    const float ax = static_cast<float>(width) - 16.0f;
    const float ay = static_cast<float>(height) * 0.5f;
    arrow.addTriangle({ax - 5.0f, ay - 3.0f}, {ax + 5.0f, ay - 3.0f}, {ax, ay + 4.0f});
    g.setColour(kTextDim);
    g.fillPath(arrow);
}

// ---------------------------------------------------------------------------
// TutorialView
// ---------------------------------------------------------------------------

SproutEditor::TutorialView::TutorialView() {
    auto addLabel = [this](const juce::String& text, const juce::Font& font,
                           const juce::Colour& colour, int x, int y, int w, int h,
                           juce::Justification justification) {
        auto label = std::make_unique<juce::Label>();
        label->setText(text, juce::dontSendNotification);
        label->setFont(font);
        label->setColour(juce::Label::textColourId, colour);
        label->setJustificationType(justification);
        label->setBounds(x, y, w, h);
        addAndMakeVisible(label.get());
        labels_.push_back(std::move(label));
    };

    addLabel("HOW TO DIAL IN THE SOUND",
             juce::Font(juce::FontOptions(20.0f).withStyle("Bold")), kWarmMid,
             0, 0, 940, 28, juce::Justification::centred);

    int y = 44;
    for (const auto& section : kTutorialSections) {
        addLabel(section.heading,
                 juce::Font(juce::FontOptions(13.0f).withStyle("Bold")), kWarmHi,
                 40, y, 900, 18, juce::Justification::topLeft);
        // Wrap the body at ~108 characters per line. (v5: the heading
        // gap is 18 px and the inter-section gap 10 px — with 8 sections
        // the old 22/14 spacing ran past the bottom of the 580 px view
        // and cut section 7 off. Total content height is now 574 px.)
        const juce::String body(section.body);
        juce::StringArray lines;
        juce::String current;
        for (const auto& word : juce::StringArray::fromTokens(body, " ", "")) {
            if (current.length() + word.length() + 1 > 108) {
                lines.add(current);
                current = word;
            } else {
                current = current.isEmpty() ? word : current + " " + word;
            }
        }
        if (current.isNotEmpty())
            lines.add(current);
        addLabel(lines.joinIntoString("\n"),
                 juce::Font(juce::FontOptions(11.0f)), kTextDim,
                 40, y + 18, 900, lines.size() * 17, juce::Justification::topLeft);
        y += 18 + lines.size() * 17 + 10;
    }
}

// ---------------------------------------------------------------------------
// SproutEditor
// ---------------------------------------------------------------------------

SproutEditor::SproutEditor(SproutAudioProcessor& processor)
    : AudioProcessorEditor(processor),
      processor_(processor),
      tagDropdown_(processor_, processor_.getAPVTS(), true), // BPM slider always: preview clock
      xyPad_(),
      patternView_(processor_),
      xAssignRow_(processor_, processor_.getAPVTS()),
      layerBar_(processor_),
      pianoRoll_(processor_) {
    setSize(kEditorWidth, kEditorHeight);
    setLookAndFeel(&lookAndFeel_);

    const bool standalone = true; // PLAY/BPM always shown (preview transport)

    setupLabel(titleLabel_, "SPROUT", 26.0f, true, kWarmMid,
               juce::Justification::centredLeft);
    addAndMakeVisible(titleLabel_);
    setupLabel(subtitleLabel_, "MIDI IDEA GENERATOR", 11.0f, true, kTextDim,
               juce::Justification::centredLeft);
    addAndMakeVisible(subtitleLabel_);
    setupLabel(statusLabel_, "Starting...", 11.0f, false, kTextDim,
               juce::Justification::centredRight);
    addAndMakeVisible(statusLabel_);

    tutorialButton_.setButtonText("TUTORIAL");
    tutorialButton_.onClick = [this] {
        setShowingTutorial(tutorialButton_.getToggleState());
    };
    addAndMakeVisible(tutorialButton_);
    addChildComponent(tutorialView_);

    // Tag prompt bar (always visible): opens the dropdown.
    tagBarButton_.setButtonText("Trap  v");
    tagBarButton_.onClick = [this] {
        const bool show = !tagDropdown_.isVisible();
        tagDropdown_.setVisible(show);
        if (show) {
            keyPicker_.setVisible(false);
            tagDropdown_.refresh();
        }
    };
    addAndMakeVisible(tagBarButton_);
    tagDropdown_.onClose = [this] { tagDropdown_.setVisible(false); };
    addChildComponent(tagDropdown_);

    // Big centred SPROUT button (warm gradient, via the LookAndFeel).
    sproutButton_.setButtonText("SPROUT");
    sproutButton_.setName("sprout");
    sproutButton_.setColour(juce::TextButton::textColourOffId,
                            juce::Colour(0xffffffff));
    sproutButton_.onClick = [this] { processor_.generateNewIdeas(); };
    addAndMakeVisible(sproutButton_);

    // Idea row: < name > + the 8 mini-cards.
    ideaPrevButton_.setButtonText("<");
    ideaPrevButton_.onClick = [this] {
        const int current = processor_.getCurrentIdea();
        setParamValue(Param::kIdea, static_cast<float>((current + 7) % 8));
    };
    addAndMakeVisible(ideaPrevButton_);
    ideaNextButton_.setButtonText(">");
    ideaNextButton_.onClick = [this] {
        const int current = processor_.getCurrentIdea();
        setParamValue(Param::kIdea, static_cast<float>((current + 1) % 8));
    };
    addAndMakeVisible(ideaNextButton_);
    setupLabel(ideaNameLabel_, "", 16.0f, true, kText, juce::Justification::centred);
    addAndMakeVisible(ideaNameLabel_);
    for (int i = 0; i < 8; ++i) {
        auto& card = ideaCards_[static_cast<size_t>(i)];
        card.onSelect = [this](int index) {
            setParamValue(Param::kIdea, static_cast<float>(index));
        };
        addAndMakeVisible(card);
    }

    // X/Y pad (compact) + the MIDI pattern centrepiece.
    setupLabel(padLabel_, "X/Y - PITCH / CC", 12.0f, true, kTextDim,
               juce::Justification::left);
    addAndMakeVisible(padLabel_);
    xyPad_.onChange = [this](float x, float y) {
        // Y: top = +12 semitones, centre = 0, bottom = -12.
        const int transpose = static_cast<int>(std::round((0.5f - y) * 24.0f));
        setParamValue(Param::kTranspose, static_cast<float>(transpose));
        setParamValue(Param::kMorph, x);
    };
    addAndMakeVisible(xyPad_);
    addAndMakeVisible(patternView_);
    addAndMakeVisible(xAssignRow_);

    // Layer bar: power + velocity trim + lock attachments, solo,
    // per-lane REGEN.
    for (int i = 0; i < 3; ++i) {
        layerBar_.soloButtons_[static_cast<size_t>(i)].onClick = [this, i] {
            processor_.setSoloLayer(processor_.getSoloLayer() == i ? -1 : i);
        };
        layerBar_.regenButtons_[static_cast<size_t>(i)].onClick = [this, i] {
            processor_.regenerateLayer(i);
        };
    }
    addAndMakeVisible(layerBar_);

    // Bottom bar: MIDI export, transport, view icons, key, BAR toggle.
    exportButton_.setButtonText("MIDI");
    exportButton_.onClick = [this] { exportMidi(); };
    addAndMakeVisible(exportButton_);
    setupLabel(exportHintLabel_, "Bundle / Split", 9.0f, false, kTextFaint,
               juce::Justification::centred);
    addAndMakeVisible(exportHintLabel_);
    if (standalone) {
        playButton_.setButtonText("PLAY");
        playButton_.onClick = [this] {
            processor_.setStandalonePlaying(playButton_.getToggleState());
        };
        addAndMakeVisible(playButton_);
        setupLabel(standaloneSilentLabel_,
                   "host play overrides PLAY",
                   10.0f, false, kTextFaint, juce::Justification::centred);
        addAndMakeVisible(standaloneSilentLabel_);
    }
    // Built-in preview sounds toggle. MIDI out is the point of Sprout;
    // this only silences the internal synth.
    soundsButton_.setButtonText("SOUNDS ON");
    addAndMakeVisible(soundsButton_);
    const char* viewNames[2] = {"Sound", "Roll"};
    for (int i = 0; i < 2; ++i) {
        auto& button = viewButtons_[static_cast<size_t>(i)];
        button.setButtonText(viewNames[i]);
        button.setRadioGroupId(21);
        button.onClick = [this, i] {
            setView(i == 0 ? View::Sound : View::PianoRoll);
        };
        addAndMakeVisible(button);
    }
    // v7: the key is a real button, not a label — a bordered 44 px
    // pill ("KEY  C minor  v") that opens the key picker overlay.
    // Picking a key turns Key & Scale ON and re-keys the current
    // ideas from the same seed, so the change is audible right away.
    keyButton_.setButtonText("KEY  C minor  v");
    keyButton_.onClick = [this] { showKeyPicker(); };
    addAndMakeVisible(keyButton_);
    keyPicker_.onPick = [this](int rootPc, int scale) {
        processor_.regenerateInKey(rootPc, scale);
        keyPicker_.setVisible(false);
    };
    keyPicker_.onRandom = [this] {
        processor_.regenerateRandomKey();
        keyPicker_.setVisible(false);
    };
    keyPicker_.onClose = [this] { keyPicker_.setVisible(false); };
    addChildComponent(keyPicker_);
    barsButton_.setButtonText("4 BAR");
    barsButton_.onClick = [this] {
        const int bars = static_cast<int>(getParamValue(Param::kBars)) == 0 ? 8 : 4;
        processor_.setBarsAndReshape(bars);
    };
    addAndMakeVisible(barsButton_);

    // Piano-roll view.
    setupLabel(pianoTitleLabel_, "", 14.0f, true, kText, juce::Justification::centred);
    addAndMakeVisible(pianoTitleLabel_);
    setupLabel(pianoHintLabel_,
               "drag to move  •  drag ends to resize  •  double-click add / delete",
               10.0f, false, kTextFaint, juce::Justification::left);
    addAndMakeVisible(pianoHintLabel_);
    for (int i = 0; i < 3; ++i) {
        auto& tab = pianoLayerTabs_[static_cast<size_t>(i)];
        tab.setButtonText(kLayerNames[i]);
        tab.setRadioGroupId(22);
        tab.onClick = [this, i] {
            pianoLayer_ = i;
            pianoRoll_.setLayer(i);
        };
        addAndMakeVisible(tab);
    }
    pianoTransposePrev_.setButtonText("<");
    pianoTransposePrev_.onClick = [this] {
        const float current = getParamValue(kLayerTransposeParams[pianoLayer_]);
        setParamValue(kLayerTransposeParams[pianoLayer_],
                      std::max(-12.0f, current - 1.0f));
    };
    addAndMakeVisible(pianoTransposePrev_);
    pianoTransposeNext_.setButtonText(">");
    pianoTransposeNext_.onClick = [this] {
        const float current = getParamValue(kLayerTransposeParams[pianoLayer_]);
        setParamValue(kLayerTransposeParams[pianoLayer_],
                      std::min(12.0f, current + 1.0f));
    };
    addAndMakeVisible(pianoTransposeNext_);
    setupLabel(pianoTransposeLabel_, "+0", 11.0f, false, kTextDim,
               juce::Justification::centred);
    addAndMakeVisible(pianoTransposeLabel_);
    pianoRegenButton_.setButtonText("REGEN");
    pianoRegenButton_.onClick = [this] { processor_.regenerateLayer(pianoLayer_); };
    addAndMakeVisible(pianoRegenButton_);
    addAndMakeVisible(pianoRoll_);

    // Attachments.
    auto& apvts = processor_.getAPVTS();
    for (int i = 0; i < 3; ++i) {
        layerPowerAttachments_[static_cast<size_t>(i)] =
            std::make_unique<ButtonAttachment>(
                apvts, kLayerOnParams[i], layerBar_.powerButtons_[static_cast<size_t>(i)]);
        layerVelocityAttachments_[static_cast<size_t>(i)] =
            std::make_unique<SliderAttachment>(
                apvts, kLayerVelTrimParams[i],
                layerBar_.velocitySliders_[static_cast<size_t>(i)]);
        layerLockAttachments_[static_cast<size_t>(i)] =
            std::make_unique<ButtonAttachment>(
                apvts, kLayerLockParams[i], layerBar_.lockButtons_[static_cast<size_t>(i)]);
    }
    // Lock / X slot changes must disable the REGEN buttons and refresh
    // the X ASSIGN texts immediately, not just on the next timer tick.
    for (int i = 0; i < 3; ++i) {
        apvts.addParameterListener(kLayerLockParams[i], this);
        apvts.addParameterListener(Param::kXSlotIds[i], this);
    }
    // PLAY is deliberately not attached to a parameter: the preview
    // clock always starts stopped, so reopening a project is silent
    // until Bryce or the host presses play.
    processor_.setStandalonePlaying(false);
    soundsAttachment_ = std::make_unique<ButtonAttachment>(
        apvts, Param::kSoundsOn, soundsButton_);

    generation_ = processor_.getGeneration();
    pianoRoll_.setLayer(pianoLayer_);
    refreshCards();
    setView(View::Sound);
    startTimerHz(30);
    timerCallback();
}

SproutEditor::~SproutEditor() {
    stopTimer();
#if JUCE_IOS
    // Best effort: the view's dealloc releases the interaction +
    // delegate anyway; this just removes it a touch earlier.
    if (nativeDragAttached_) {
        auto* topLevel = getTopLevelComponent();
        if (topLevel != nullptr && topLevel->getPeer() != nullptr)
            sprout::detachNativeMidiDrag(topLevel->getPeer()->getNativeHandle());
    }
#endif
    auto& apvts = processor_.getAPVTS();
    for (int i = 0; i < 3; ++i) {
        apvts.removeParameterListener(kLayerLockParams[i], this);
        apvts.removeParameterListener(Param::kXSlotIds[i], this);
    }
    setLookAndFeel(nullptr);
}

#if JUCE_IOS
void SproutEditor::attachNativeDragIfNeeded() {
    if (nativeDragAttached_)
        return;
    auto* topLevel = getTopLevelComponent();
    if (topLevel == nullptr || topLevel->getPeer() == nullptr)
        return;
    void* nativeView = topLevel->getPeer()->getNativeHandle();
    if (nativeView == nullptr)
        return;
    // Rects in the top-level view's coordinates: the pattern view's
    // position within the editor, plus the editor's position within
    // the top level (zero when the editor IS the top level, as in the
    // AUv3).
    juce::Point<int> offset(0, 0);
    if (topLevel != this)
        offset = getBounds().getPosition();
    const auto patternPos = patternView_.getBounds().getPosition() + offset;
    const auto handleRect = patternView_.getDragHandleBounds().toFloat()
        + patternPos.toFloat();
    std::array<juce::Rectangle<float>, 3> laneRects;
    for (int i = 0; i < 3; ++i)
        laneRects[static_cast<size_t>(i)] =
            patternView_.getLaneBounds(i) + patternPos.toFloat();
    SproutAudioProcessor* proc = &processor_;
    nativeDragAttached_ = sprout::attachNativeMidiDrag(
        nativeView, handleRect, laneRects,
        [proc](int layer) { return proc->prepareDragMidiFile(layer); },
        [](const juce::File& file) { sprout::deleteDragMidiFile(file); });
}
#endif

void SproutEditor::parameterChanged(const juce::String& parameterID, float /*newValue*/) {
    // May be called from the audio thread: hop to the message thread.
    // SafePointer guards the editor being destroyed before the call runs.
    juce::Component::SafePointer<SproutEditor> safe(this);
    const bool isLock = parameterID == Param::kChordsLock
        || parameterID == Param::kMelodyLock || parameterID == Param::kBassLock;
    const bool isXSlot = parameterID == Param::kXSlotIds[0]
        || parameterID == Param::kXSlotIds[1] || parameterID == Param::kXSlotIds[2];
    if (!isLock && !isXSlot)
        return;
    juce::MessageManager::callAsync([safe, isLock, isXSlot] {
        if (safe == nullptr)
            return;
        if (isLock)
            safe->updateLockStates();
        if (isXSlot)
            safe->xAssignRow_.refresh();
    });
}

void SproutEditor::updateLockStates() {
    for (int i = 0; i < 3; ++i) {
        const bool locked = processor_.isLayerLocked(i);
        layerBar_.regenButtons_[static_cast<size_t>(i)].setEnabled(!locked);
        layerBar_.lockButtons_[static_cast<size_t>(i)].setButtonText(
            locked ? "LOCKED" : "LOCK");
    }
    // The piano roll's REGEN works on the same lane as the layer bar.
    pianoRegenButton_.setEnabled(!processor_.isLayerLocked(pianoLayer_));
}

// v5 drag test seams (see the header).
juce::Rectangle<int> SproutEditor::getPatternDragHandleBounds() const {
    return patternView_.getDragHandleBounds();
}

int SproutEditor::patternDragLayerAtPoint(juce::Point<float> point) const {
    return patternView_.dragLayerAtPoint(point);
}

bool SproutEditor::isPatternDraggingMidi() const {
    return patternView_.isDraggingMidi();
}

juce::File SproutEditor::getPatternDragFile() const {
    return patternView_.getCurrentDragFile();
}

void SproutEditor::paint(juce::Graphics& g) {
    g.fillAll(kBackground);
    // Warm ember glow, top-centre.
    juce::ColourGradient glow(kBackgroundGlow.withAlpha(0.9f),
                              kEditorWidth * 0.5f, -120.0f,
                              kBackground.withAlpha(0.0f),
                              kEditorWidth * 0.5f, 620.0f, true);
    g.setGradientFill(glow);
    g.fillRect(getLocalBounds());
}

void SproutEditor::resized() {
    titleLabel_.setBounds(20, 10, 200, 28);
    subtitleLabel_.setBounds(20, 38, 200, 14);
    // Status text, right-justified, ending before the TUTORIAL
    // button (872) — it used to run underneath it and "Idea 1/8"
    // was clipped in the live screenshot.
    statusLabel_.setBounds(560, 38, 300, 14);
    tutorialButton_.setBounds(872, 10, 90, 40);
    tutorialView_.setBounds(20, 60, 940, 580);
    tagDropdown_.setBounds(0, 0, kEditorWidth, kEditorHeight);

    tagBarButton_.setBounds(230, 58, 520, 36);
    sproutButton_.setBounds(380, 98, 220, 40);

    // Idea browser row + bigger mini-cards (40 x 40 arrows, v4).
    ideaPrevButton_.setBounds(380, 140, 40, 40);
    ideaNameLabel_.setBounds(424, 146, 132, 28);
    ideaNextButton_.setBounds(560, 140, 40, 40);
    for (int i = 0; i < 8; ++i)
        ideaCards_[static_cast<size_t>(i)].setBounds(
            layout::kIdeaCards.x + i * 118, layout::kIdeaCards.y,
            layout::kIdeaCardWidth, layout::kIdeaCardHeight);

    // MIDI centrepiece + compact X/Y pad + X ASSIGN row.
    patternView_.setBounds(layout::kPatternView.x, layout::kPatternView.y,
                           layout::kPatternView.w, layout::kPatternView.h);
    padLabel_.setBounds(layout::kXyPad.x, layout::kXyPad.y - 16, 200, 14);
    xyPad_.setBounds(layout::kXyPad.x, layout::kXyPad.y,
                     layout::kXyPad.w, layout::kXyPad.h);
    xAssignRow_.setBounds(layout::kXAssignRow.x, layout::kXAssignRow.y,
                          layout::kXAssignRow.w, layout::kXAssignRow.h);
    layerBar_.setBounds(layout::kLayerBar.x, layout::kLayerBar.y,
                        layout::kLayerBar.w, layout::kLayerBar.h);

    // Bottom bar.
    exportButton_.setBounds(16, 624, 72, 40);
    exportHintLabel_.setBounds(16, 668, 90, 12);
    playButton_.setBounds(96, 624, 72, 40);
    soundsButton_.setBounds(176, 624, 128, 40);
    standaloneSilentLabel_.setBounds(96, 668, 208, 12);
    for (int i = 0; i < 2; ++i)
        viewButtons_[static_cast<size_t>(i)].setBounds(408 + i * 80, 624, 72, 40);
    // v7: the key button is a 44 px pill; the 4/8 BAR toggle matches
    // it at 44 px tall. The picker overlay covers the whole editor.
    keyButton_.setBounds(layout::kKeyButton.x, layout::kKeyButton.y,
                         layout::kKeyButton.w, layout::kKeyButton.h);
    barsButton_.setBounds(892, 620, 68, 44);
    keyPicker_.setBounds(0, 0, kEditorWidth, kEditorHeight);

    // Piano-roll view.
    pianoTitleLabel_.setBounds(20, 100, 940, 28);
    for (int i = 0; i < 3; ++i)
        pianoLayerTabs_[static_cast<size_t>(i)].setBounds(20 + i * 120, 136, 110, 40);
    pianoHintLabel_.setBounds(380, 148, 330, 16);
    pianoTransposePrev_.setBounds(720, 136, 40, 40);
    pianoTransposeLabel_.setBounds(764, 148, 28, 16);
    pianoTransposeNext_.setBounds(796, 136, 40, 40);
    pianoRegenButton_.setBounds(844, 136, 116, 40);
    pianoRoll_.setBounds(20, 180, 940, 440);
}

void SproutEditor::timerCallback() {
#if JUCE_IOS
    // Attach the native drag interaction once the editor's peer (its
    // UIView) exists — the peer only appears once the host shows the
    // editor. Until then this is a no-op.
    attachNativeDragIfNeeded();
#endif
    auto gen = processor_.getGeneration();
    const int selected = processor_.getCurrentIdea();
    if (gen != generation_ || selected != lastSelectedIdea_) {
        generation_ = gen;
        lastSelectedIdea_ = selected;
        refreshCards();
        if (currentView_ == View::PianoRoll)
            pianoRoll_.refresh();
    }
    if (selected >= 0 && selected < 8 && generation_)
        ideaCards_[static_cast<size_t>(selected)].setPlayhead(
            processor_.getLoopPositionBeats(), processor_.isPlaying());

    statusLabel_.setText(processor_.getStatusText(), juce::dontSendNotification);
    ideaNameLabel_.setText(processor_.getCurrentIdeaName(),
                           juce::dontSendNotification);
    updateTagBarText();

    // X/Y pad dot follows the parameters.
    const float morph = getParamValue(Param::kMorph);
    const int transpose = static_cast<int>(getParamValue(Param::kTranspose));
    xyPad_.setPosition(morph, 0.5f - static_cast<float>(transpose) / 24.0f);

    // Layer solo states.
    const int solo = processor_.getSoloLayer();
    for (int i = 0; i < 3; ++i) {
        layerBar_.soloButtons_[static_cast<size_t>(i)].setToggleState(
            solo == i, juce::dontSendNotification);
    }

    // Lock states (REGEN enable + LOCK/LOCKED text) and X ASSIGN texts.
    // The APVTS listener also syncs these immediately on change; the
    // timer is the backstop for host-automation changes.
    updateLockStates();
    xAssignRow_.refresh();

    // Key button text from the resolved generation settings, and the
    // picker's highlight if it is open (in case the dropdown changed
    // the key while it was showing).
    updateKeyButtonText();
    if (keyPicker_.isVisible() && generation_)
        keyPicker_.refresh(generation_->settings.rootPc, generation_->settings.scale,
                           getParamValue(Param::kKeyScaleOn) > 0.5f);

    // Bars toggle + piano transpose label.
    barsButton_.setButtonText(
        static_cast<int>(getParamValue(Param::kBars)) == 0 ? "4 BAR" : "8 BAR");
    const int layerTranspose = static_cast<int>(
        getParamValue(kLayerTransposeParams[pianoLayer_]));
    pianoTransposeLabel_.setText(
        (layerTranspose >= 0 ? "+" : "") + juce::String(layerTranspose),
        juce::dontSendNotification);
    pianoTitleLabel_.setText(
        processor_.getCurrentIdeaName() + "  -  " + kLayerNames[pianoLayer_],
        juce::dontSendNotification);

    playButton_.setButtonText(processor_.isStandalonePlaying() ? "STOP" : "PLAY");
    soundsButton_.setButtonText(soundsButton_.getToggleState() ? "SOUNDS ON" : "SOUNDS OFF");

    if (tagDropdown_.isVisible())
        tagDropdown_.refresh();
    if (currentView_ == View::PianoRoll && processor_.isPlaying())
        pianoRoll_.repaint();
    if (processor_.isPlaying())
        patternView_.repaint();
}

void SproutEditor::refreshCards() {
    const double loopBeats = generation_
        ? loopLengthBeats(generation_->settings) : 16.0;
    for (int i = 0; i < 8; ++i) {
        const Idea* idea = generation_
            ? &generation_->ideas[static_cast<size_t>(i)] : nullptr;
        const juce::String name = idea ? ideaName(idea->seed) : juce::String();
        ideaCards_[static_cast<size_t>(i)].setData(
            idea, name, loopBeats, i, i == lastSelectedIdea_,
            processor_.getLoopPositionBeats(), processor_.isPlaying());
    }
}

void SproutEditor::setParamValue(const char* paramId, float value) {
    setParam(processor_.getAPVTS(), paramId, value);
}

float SproutEditor::getParamValue(const char* paramId) const {
    return getParam(processor_.getAPVTS(), paramId);
}

void SproutEditor::setView(View view) {
    currentView_ = view;
    const bool sound = (view == View::Sound);
    const bool piano = (view == View::PianoRoll);
    const bool tutorial = (view == View::Tutorial);

    sproutButton_.setVisible(sound);
    ideaPrevButton_.setVisible(sound);
    ideaNextButton_.setVisible(sound);
    ideaNameLabel_.setVisible(sound);
    for (auto& card : ideaCards_)
        card.setVisible(sound);
    padLabel_.setVisible(sound);
    xyPad_.setVisible(sound);
    patternView_.setVisible(sound);
    xAssignRow_.setVisible(sound);
    layerBar_.setVisible(sound);

    pianoTitleLabel_.setVisible(piano);
    pianoHintLabel_.setVisible(piano);
    for (auto& tab : pianoLayerTabs_)
        tab.setVisible(piano);
    pianoTransposePrev_.setVisible(piano);
    pianoTransposeNext_.setVisible(piano);
    pianoTransposeLabel_.setVisible(piano);
    pianoRegenButton_.setVisible(piano);
    pianoRoll_.setVisible(piano);

    tutorialView_.setVisible(tutorial);

    viewButtons_[0].setToggleState(sound, juce::dontSendNotification);
    viewButtons_[1].setToggleState(piano, juce::dontSendNotification);
    tutorialButton_.setToggleState(tutorial, juce::dontSendNotification);

    // Overlays close on a view change.
    tagDropdown_.setVisible(false);
    keyPicker_.setVisible(false);

    if (piano)
        pianoRoll_.refresh();
    repaint();
}

void SproutEditor::setShowingTutorial(bool show) {
    setView(show ? View::Tutorial : View::Sound);
}

void SproutEditor::exportMidi() {
    // MIDI file export is the guaranteed route to Bryce's own keyboard
    // sounds if StudioPort does not forward live MIDI. JUCE's own file
    // browser is used (useOSNativeDialogBox = false): native macOS
    // dialogs are the kind of desktop framework emulation may not
    // provide. Where the emulated filesystem lands is still unverified
    // until Bryce tests it in StudioPort.
    juce::PopupMenu menu;
    menu.addItem(1, "Bundle - one file, all three layers");
    menu.addItem(2, "Split - three files, one per layer");
    menu.showMenuAsync(juce::PopupMenu::Options(),
                       [this](int result) {
        if (result != 1 && result != 2)
            return;
        const bool split = (result == 2);
        auto chooser = std::make_shared<juce::FileChooser>(
            split ? "Export idea as three MIDI files"
                  : "Export idea as a MIDI file",
            juce::File::getSpecialLocation(juce::File::userDocumentsDirectory)
                .getChildFile("Sprout-" + processor_.getCurrentIdeaName() + ".mid"),
            "*.mid", false);
        chooser->launchAsync(juce::FileBrowserComponent::saveMode
                                | juce::FileBrowserComponent::canSelectFiles,
                            [this, split, chooser](const juce::FileChooser& fc) {
            auto file = fc.getResult();
            if (file == juce::File{})
                return;
            if (!file.hasFileExtension(".mid"))
                file = file.withFileExtension(".mid");
            if (split)
                processor_.exportCurrentIdeaMidiSplit(file);
            else
                processor_.exportCurrentIdeaMidi(file);
        });
    });
}

// v7: the key picker highlights the current key, then opens over
// the editor (the tag dropdown closes — only one overlay at a time).
void SproutEditor::showKeyPicker() {
    tagDropdown_.setVisible(false);
    if (generation_)
        keyPicker_.refresh(generation_->settings.rootPc, generation_->settings.scale,
                           getParamValue(Param::kKeyScaleOn) > 0.5f);
    keyPicker_.setVisible(true);
}

void SproutEditor::updateKeyButtonText() {
    if (!generation_)
        return;
    const juce::String text = "KEY  "
        + juce::String(keyName(generation_->settings.rootPc)) + " "
        + scaleName(generation_->settings.scale) + "  v";
    if (text != lastKeyButtonText_) {
        lastKeyButtonText_ = text;
        keyButton_.setButtonText(text);
    }
}

void SproutEditor::updateTagBarText() {
    juce::String text(tagName(static_cast<int>(getParamValue(Param::kTag))));
    const int mood = static_cast<int>(getParamValue(Param::kMood));
    if (mood != kMoodNone)
        text += "  -  " + juce::String(moodName(mood));
    if (getParamValue(Param::kKeyScaleOn) > 0.5f && generation_)
        text += "  -  " + juce::String(keyName(generation_->settings.rootPc))
            + " " + scaleName(generation_->settings.scale);
    text += "  v";
    tagBarButton_.setButtonText(text);
}
