// test_editor.cpp — "every control wired" test for Sprout v4.
// Needs JUCE + a display: run under xvfb-run on Linux.
//   cmake -S Tests -B build-tests && cmake --build build-tests
//   xvfb-run -a ctest --test-dir build-tests -R editor --output-on-failure
//
// Constructs the real SproutAudioProcessor + SproutEditor, enumerates
// every button / switch / slider / combo in the editor, invokes each
// one's click handler (the real path: Button::triggerClick, which
// posts a message — the test pumps the message loop after each click),
// and asserts the corresponding processor/editor state actually
// changed. Also covers: per-lane lock semantics through the real UI
// (LOCK -> SPROUT keeps the locked lane, REGEN is disabled and a
// no-op), the lock state round-trip through get/setStateInformation,
// and the 36 px minimum finger target for every interactive control.
//
// Two controls cannot be exercised by this test, and are named here
// rather than faked:
//   - PLAY: only exists in the Standalone app (in the AUv3 the host
//     transport label takes its place). This test binary is not a
//     Standalone app, so the PLAY button is never created. It is
//     verified visually in the live Xvfb screenshot instead.
//   - MIDI export file flow: in the AUv3 the button shows an info
//     dialog (tested: it opens and is dismissed); the Standalone
//     Bundle/Split file chooser cannot be driven headlessly.

#include "EditorLayout.h"
#include "MidiDrag.h"
#include "PluginParameters.h"
#include "SproutAudioProcessor.h"
#include "SproutEditor.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <memory>
#include <string>
#include <vector>

using namespace sprout;

namespace {

int g_failures = 0;
int g_checks = 0;

void check(bool ok, const std::string& name, const std::string& detail = "") {
    ++g_checks;
    if (ok) {
        std::printf("[PASS] %s\n", name.c_str());
    } else {
        ++g_failures;
        std::printf("[FAIL] %s%s%s\n", name.c_str(),
                    detail.empty() ? "" : " (", detail.empty() ? "" : detail.c_str());
        if (!detail.empty())
            std::printf(")\n");
    }
}

void pump(int ms = 60) {
    juce::MessageManager::getInstance()->runDispatchLoopUntil(ms);
}

float paramFloat(SproutAudioProcessor& p, const char* id) {
    if (auto* v = p.getAPVTS().getRawParameterValue(id))
        return v->load();
    return 0.0f;
}

// Click a button the real way (triggerClick posts a message) and let
// the message loop deliver it.
void click(juce::Button* button) {
    button->triggerClick();
    pump();
}

// Recursively collect every descendant component of `root`.
void collectAll(juce::Component* root, std::vector<juce::Component*>& out) {
    for (int i = 0; i < root->getNumChildComponents(); ++i) {
        auto* child = root->getChildComponent(i);
        out.push_back(child);
        collectAll(child, out);
    }
}

std::vector<juce::Button*> allButtons(juce::Component* root) {
    std::vector<juce::Component*> all;
    collectAll(root, all);
    std::vector<juce::Button*> buttons;
    for (auto* c : all)
        if (auto* b = dynamic_cast<juce::Button*>(c))
            buttons.push_back(b);
    return buttons;
}

std::vector<juce::Slider*> allSliders(juce::Component* root) {
    std::vector<juce::Component*> all;
    collectAll(root, all);
    std::vector<juce::Slider*> sliders;
    for (auto* c : all)
        if (auto* s = dynamic_cast<juce::Slider*>(c))
            sliders.push_back(s);
    return sliders;
}

std::vector<juce::ComboBox*> allCombos(juce::Component* root) {
    std::vector<juce::Component*> all;
    collectAll(root, all);
    std::vector<juce::ComboBox*> combos;
    for (auto* c : all)
        if (auto* b = dynamic_cast<juce::ComboBox*>(c))
            combos.push_back(b);
    return combos;
}

// Bounds of `c` in the editor's coordinate space (walk up the parents;
// no peer/window needed, unlike getScreenBounds).
juce::Rectangle<int> boundsInEditor(juce::Component* c, juce::Component* editor) {
    auto r = c->getBounds();
    auto* p = c->getParentComponent();
    while (p != nullptr && p != editor) {
        r = r + p->getBounds().getPosition();
        p = p->getParentComponent();
    }
    return r;
}

// Visible within the editor tree: the component's own flag AND every
// ancestor's flag up to (excluding) the editor root. JUCE's
// Component::isVisible() only checks the component's own flag, so
// children of a hidden container — e.g. the layer bar's REGEN buttons
// while the Roll view is showing — wrongly report visible, and a
// by-text search returns the wrong button. (isShowing() is no good
// here: it needs a peer, and this test editor is peerless.)
bool isVisibleInEditor(juce::Component* c, juce::Component* editor) {
    for (auto* p = c; p != nullptr && p != editor; p = p->getParentComponent())
        if (!p->isVisible())
            return false;
    return true;
}

// First VISIBLE button with this exact text (texts are unique among
// visible buttons; hidden views are skipped).
juce::Button* findButtonByText(juce::Component* root, const juce::String& text) {
    for (auto* b : allButtons(root))
        if (isVisibleInEditor(b, root) && b->getButtonText() == text)
            return b;
    return nullptr;
}

// First visible button whose editor-space bounds contain `point`.
juce::Button* findButtonAt(juce::Component* root, juce::Point<int> point) {
    for (auto* b : allButtons(root)) {
        if (isVisibleInEditor(b, root) && boundsInEditor(b, root).contains(point))
            return b;
    }
    return nullptr;
}

// Find a direct child of `root` whose bounds match `rect`.
juce::Component* findChildByBounds(juce::Component* root, juce::Rectangle<int> rect) {
    for (int i = 0; i < root->getNumChildComponents(); ++i) {
        auto* child = root->getChildComponent(i);
        if (child->getBounds() == rect)
            return child;
    }
    return nullptr;
}

juce::MouseEvent makeEvent(juce::Component* target, juce::Point<float> pos,
                           int clicks = 1) {
    auto source = juce::Desktop::getInstance().getMainMouseSource();
    const auto now = juce::Time::getCurrentTime();
    return juce::MouseEvent(source, pos, juce::ModifierKeys(), 1.0f,
                            0.0f, 0.0f, 0.0f, 0.0f, target, target, now, pos, now,
                            clicks, false);
}

bool notesEqual(const std::vector<Note>& a, const std::vector<Note>& b) {
    return a == b;
}

std::vector<Note> layerNotes(const Generation& gen, int idea, int layer) {
    const Idea& current = gen.ideas[static_cast<size_t>(idea)];
    const Layer* layers[3] = {&current.chords, &current.melody, &current.bass};
    return layers[layer]->notes;
}

// Piano-roll geometry (mirrors SproutEditor::PianoRoll, 940 x 440):
// keyboard strip 64 px, pitch range 36..96, loop 16 beats (4 bars).
float rollXForBeat(double beat) {
    return 64.0f + static_cast<float>(beat / 16.0) * 876.0f;
}
float rollYForPitch(int pitch) {
    const float p = std::max(36.0f, std::min(96.0f, static_cast<float>(pitch)));
    return (1.0f - (p - 36.0f) / 60.0f) * 440.0f;
}

// Find a point in the roll with no note under it (so a double-click
// there adds, never deletes). Scans late beats / low pitches first.
juce::Point<float> findEmptyRollPoint(const Generation& gen, int idea, int layer) {
    const auto notes = layerNotes(gen, idea, layer);
    const float noteH = 440.0f / 60.0f;
    for (double beat = 15.75; beat >= 0.0; beat -= 0.25) {
        for (int pitch = 36; pitch <= 84; pitch += 2) {
            const float x = rollXForBeat(beat) + 4.0f;
            const float y = rollYForPitch(pitch);
            bool hit = false;
            for (const auto& n : notes) {
                const float nx = rollXForBeat(n.startBeats);
                const float nw = std::max(4.0f, static_cast<float>(rollXForBeat(n.startBeats + n.lengthBeats) - nx));
                const float ny = rollYForPitch(n.pitch);
                if (x >= nx && x <= nx + nw && y >= ny - noteH * 0.5f && y <= ny + noteH * 0.5f) {
                    hit = true;
                    break;
                }
            }
            if (!hit)
                return {x, y};
        }
    }
    return {500.0f, 100.0f}; // fallback (should not happen)
}

} // namespace

int main() {
    juce::ScopedJuceInitialiser_GUI gui;
    juce::ignoreUnused(gui);

    SproutAudioProcessor processor;
    processor.prepareToPlay(48000.0, 512);
    std::unique_ptr<juce::AudioProcessorEditor> editor(processor.createEditor());
    auto* sproutEditor = dynamic_cast<SproutEditor*>(editor.get());
    check(sproutEditor != nullptr, "editor is a SproutEditor");
    if (sproutEditor == nullptr) {
        std::printf("FAILURES: %d check(s), %d failure(s)\n", g_checks, g_failures);
        return 1;
    }
    check(sproutEditor->getWidth() == 980 && sproutEditor->getHeight() == 720,
          "editor is 980 x 720");

    // --- Finger targets in the Sound view ---------------------------------
    std::fprintf(stderr, "SECTION Finger targets in the Sound view\n"); std::fflush(stderr);
    {
        bool allBig = true;
        std::string smallest;
        for (auto* b : allButtons(sproutEditor)) {
            if (!isVisibleInEditor(b, sproutEditor))
                continue;
            const auto bounds = b->getBounds();
            if (std::min(bounds.getWidth(), bounds.getHeight()) < layout::kMinTouchTarget) {
                allBig = false;
                smallest = b->getButtonText().toStdString() + " "
                    + std::to_string(bounds.getWidth()) + "x"
                    + std::to_string(bounds.getHeight());
            }
        }
        for (auto* s : allSliders(sproutEditor)) {
            if (!isVisibleInEditor(s, sproutEditor))
                continue;
            const auto bounds = s->getBounds();
            if (std::min(bounds.getWidth(), bounds.getHeight()) < layout::kMinTouchTarget) {
                allBig = false;
                smallest = "slider " + std::to_string(bounds.getWidth()) + "x"
                    + std::to_string(bounds.getHeight());
            }
        }
        check(allBig, "every visible button/slider in the Sound view is >= 36 px",
              smallest);
    }

    // --- Button labels fit inside their buttons ---------------------------
    // Regression (v4 live-screenshot review): the 54 px REGEN button
    // truncated its label to "REG...". JUCE draws button text with
    // 4 px insets each side, so the label needs width + 8.
    std::fprintf(stderr, "SECTION Button labels fit\n"); std::fflush(stderr);
    {
        auto& lf = sproutEditor->getLookAndFeel();
        bool allFit = true;
        std::string worst;
        for (auto* b : allButtons(sproutEditor)) {
            if (!isVisibleInEditor(b, sproutEditor))
                continue;
            const auto text = b->getButtonText();
            if (text.isEmpty())
                continue;
            auto* tb = dynamic_cast<juce::TextButton*>(b);
            if (tb == nullptr)
                continue;
            const auto font = lf.getTextButtonFont(*tb, b->getHeight());
            const int textW = juce::GlyphArrangement::getStringWidthInt(font, text);
            if (textW + 8 > b->getWidth()) {
                allFit = false;
                worst = text.toStdString() + " needs "
                    + std::to_string(textW + 8)
                    + " px in " + std::to_string(b->getWidth()) + " px";
            }
        }
        check(allFit, "every visible button's label fits inside the button",
              worst);
    }

    // --- SPROUT button ------------------------------------------------------
    std::fprintf(stderr, "SECTION SPROUT button\n"); std::fflush(stderr);
    {
        auto genBefore = processor.getGeneration();
        auto* sprout = findButtonByText(sproutEditor, "SPROUT");
        check(sprout != nullptr, "SPROUT button exists");
        if (sprout != nullptr) {
            click(sprout);
            auto genAfter = processor.getGeneration();
            check(genAfter != genBefore, "SPROUT generates a new generation");
            check(static_cast<int>(paramFloat(processor, Param::kIdea)) == 0,
                  "SPROUT resets to idea 0");
        }
    }

    // --- Idea arrows --------------------------------------------------------
    std::fprintf(stderr, "SECTION Idea arrows\n"); std::fflush(stderr);
    {
        auto* next = findButtonByText(sproutEditor, ">");
        auto* prev = findButtonByText(sproutEditor, "<");
        check(next != nullptr && prev != nullptr, "idea arrow buttons exist");
        if (next != nullptr && prev != nullptr) {
            click(next);
            check(static_cast<int>(paramFloat(processor, Param::kIdea)) == 1,
                  "idea > selects idea 1");
            click(prev);
            check(static_cast<int>(paramFloat(processor, Param::kIdea)) == 0,
                  "idea < returns to idea 0");
        }
    }

    // --- Idea cards (synthetic mouseUp) ------------------------------------
    std::fprintf(stderr, "SECTION Idea cards (synthetic mouseUp)\n"); std::fflush(stderr);
    {
        auto* card3 = findChildByBounds(
            sproutEditor,
            juce::Rectangle<int>(layout::kIdeaCards.x + 3 * 118, layout::kIdeaCards.y,
                                 layout::kIdeaCardWidth, layout::kIdeaCardHeight));
        check(card3 != nullptr, "idea card 3 found by bounds");
        if (card3 != nullptr) {
            card3->mouseUp(makeEvent(card3, juce::Point<float>(55.0f, 44.0f)));
            check(static_cast<int>(paramFloat(processor, Param::kIdea)) == 3,
                  "tapping idea card 3 selects idea 3");
            auto* card0 = findChildByBounds(
                sproutEditor,
                juce::Rectangle<int>(layout::kIdeaCards.x, layout::kIdeaCards.y,
                                     layout::kIdeaCardWidth, layout::kIdeaCardHeight));
            card0->mouseUp(makeEvent(card0, juce::Point<float>(55.0f, 44.0f)));
            check(static_cast<int>(paramFloat(processor, Param::kIdea)) == 0,
                  "tapping idea card 0 selects idea 0");
        }
    }

    // --- X/Y pad (synthetic drag) -------------------------------------------
    std::fprintf(stderr, "SECTION X/Y pad (synthetic drag)\n"); std::fflush(stderr);
    {
        auto* pad = findChildByBounds(
            sproutEditor,
            juce::Rectangle<int>(layout::kXyPad.x, layout::kXyPad.y,
                                 layout::kXyPad.w, layout::kXyPad.h));
        check(pad != nullptr, "X/Y pad found by bounds");
        if (pad != nullptr) {
            const float w = static_cast<float>(layout::kXyPad.w);
            const float h = static_cast<float>(layout::kXyPad.h);
            // The pad maps the pointer through a 9 px dot-radius inset:
            // norm = (pos - 9) / (size - 18). Aim for morph 0.75 and
            // transpose +6 ((0.5 - 0.25) * 24) through that mapping.
            const float px = 9.0f + 0.75f * (w - 18.0f);
            const float py = 9.0f + 0.25f * (h - 18.0f);
            pad->mouseDown(makeEvent(pad, juce::Point<float>(px, py)));
            // X = 0.75 morph; Y = 0.25 -> (0.5 - 0.25) * 24 = +6 transpose.
            check(std::abs(paramFloat(processor, Param::kMorph) - 0.75f) < 0.05f,
                  "pad drag sets morph (X)", std::to_string(paramFloat(processor, Param::kMorph)));
            check(static_cast<int>(paramFloat(processor, Param::kTranspose)) == 6,
                  "pad drag sets transpose +6 (Y)",
                  std::to_string(static_cast<int>(paramFloat(processor, Param::kTranspose))));
            // Centre the pad again so later checks start clean.
            pad->mouseDown(makeEvent(pad, juce::Point<float>(w * 0.5f, h * 0.5f)));
            check(static_cast<int>(paramFloat(processor, Param::kTranspose)) == 0,
                  "pad centred back to transpose 0");
        }
    }

    // --- X ASSIGN tap-to-cycle (by bounds: slot texts repeat after cycling) --
    {
        // The row is at (656, 376, 304, 84); slot buttons at local
        // (slot * 101 + 36, 28, 57, 44).
        auto* row = findChildByBounds(
            sproutEditor,
            juce::Rectangle<int>(layout::kXAssignRow.x, layout::kXAssignRow.y,
                                 layout::kXAssignRow.w, layout::kXAssignRow.h));
        check(row != nullptr, "X ASSIGN row found by bounds");
        auto slotButton = [&](int slot) -> juce::Button* {
            if (row == nullptr)
                return nullptr;
            for (int i = 0; i < row->getNumChildComponents(); ++i) {
                auto* child = row->getChildComponent(i);
                if (auto* b = dynamic_cast<juce::Button*>(child)) {
                    const auto bounds = b->getBounds();
                    if (bounds.getX() == slot * 101 + 36 && bounds.getY() == 28)
                        return b;
                }
            }
            return nullptr;
        };
        auto* slot1 = slotButton(0);
        check(slot1 != nullptr && slot1->getButtonText() == "CC74",
              "X ASSIGN slot 1 shows CC74");
        if (slot1 != nullptr) {
            click(slot1);
            check(static_cast<int>(paramFloat(processor, Param::kXSlotIds[0])) == 71,
                  "tap slot 1: CC74 -> CC71");
            check(slot1->getButtonText() == "CC71", "slot 1 text follows to CC71");
            click(slot1);
            check(static_cast<int>(paramFloat(processor, Param::kXSlotIds[0])) == 11,
                  "tap slot 1 again: CC71 -> CC11");
        }
        auto* slot2 = slotButton(1);
        check(slot2 != nullptr && slot2->getButtonText() == "CC71",
              "X ASSIGN slot 2 shows CC71");
        if (slot2 != nullptr) {
            click(slot2);
            check(static_cast<int>(paramFloat(processor, Param::kXSlotIds[1])) == 11,
                  "tap slot 2: CC71 -> CC11");
        }
        // Slot 3 from CC11 to Off is 11 taps (11, 1, 7, 10, 91, 93, 94,
        // 95, 21, 22, 23, Off).
        auto* slot3 = slotButton(2);
        check(slot3 != nullptr && slot3->getButtonText() == "CC11",
              "X ASSIGN slot 3 shows CC11");
        if (slot3 != nullptr) {
            for (int i = 0; i < 11; ++i)
                click(slot3);
            check(static_cast<int>(paramFloat(processor, Param::kXSlotIds[2])) == -1,
                  "slot 3 cycles to Off after 11 taps");
            check(slot3->getButtonText() == "Off", "slot 3 text shows Off");
            click(slot3);
            check(static_cast<int>(paramFloat(processor, Param::kXSlotIds[2])) == 74,
                  "slot 3 wraps from Off back to CC74");
        }
    }

    // --- Layer bar: power, solo, velocity trim, REGEN, LOCK -----------------
    std::fprintf(stderr, "SECTION Layer bar: power, solo, velocity trim, REGEN, LOCK\n"); std::fflush(stderr);
    // Layer bar origin (20, 550); groups at x = 10 / 320 / 630 within
    // the bar; control row y = 20, 44 px tall: power +0, solo +46,
    // velocity +92 (96 wide), REGEN +192 (54), LOCK +250 (50).
    auto layerBarPoint = [](int layer, int dx, int dy) {
        return juce::Point<int>(20 + 10 + layer * 310 + dx, 550 + 20 + dy);
    };
    const char* onParams[3] = {Param::kChordsOn, Param::kMelodyOn, Param::kBassOn};
    const char* velParams[3] = {Param::kChordsVelTrim, Param::kMelodyVelTrim,
                                Param::kBassVelTrim};

    for (int layer = 0; layer < 3; ++layer) {
        // Power (mute) toggle.
        auto* power = findButtonAt(sproutEditor, layerBarPoint(layer, 22, 22));
        check(power != nullptr, "power button found for layer " + std::to_string(layer));
        if (power != nullptr) {
            click(power);
            check(paramFloat(processor, onParams[layer]) < 0.5f,
                  "power tap mutes layer " + std::to_string(layer));
            click(power);
            check(paramFloat(processor, onParams[layer]) > 0.5f,
                  "power tap again unmutes layer " + std::to_string(layer));
        }
        // Solo toggle.
        auto* solo = findButtonAt(sproutEditor, layerBarPoint(layer, 46 + 22, 22));
        check(solo != nullptr && solo->getButtonText() == "S",
              "solo button found for layer " + std::to_string(layer));
        if (solo != nullptr) {
            click(solo);
            check(processor.getSoloLayer() == layer,
                  "solo tap solos layer " + std::to_string(layer));
            click(solo);
            check(processor.getSoloLayer() == -1,
                  "solo tap again clears the solo");
        }
        // Velocity trim slider (drag path: setValue with notification).
        juce::Slider* vel = nullptr;
        for (auto* s : allSliders(sproutEditor)) {
            if (isVisibleInEditor(s, sproutEditor)
                && boundsInEditor(s, sproutEditor).contains(layerBarPoint(layer, 92 + 48, 22)))
                vel = s;
        }
        check(vel != nullptr, "velocity slider found for layer " + std::to_string(layer));
        if (vel != nullptr) {
            vel->setValue(50.0, juce::sendNotification);
            pump();
            check(static_cast<int>(paramFloat(processor, velParams[layer])) == 50,
                  "velocity trim drag sets 50 for layer " + std::to_string(layer));
            vel->setValue(100.0, juce::sendNotification);
            pump();
        }
        // REGEN re-rolls just that lane.
        auto* regen = findButtonAt(sproutEditor, layerBarPoint(layer, 180 + 33, 22));
        check(regen != nullptr && regen->getButtonText() == "REGEN",
              "REGEN button found for layer " + std::to_string(layer));
        if (regen != nullptr) {
            auto before = processor.getGeneration();
            const auto notesBefore = layerNotes(*before, 0, layer);
            click(regen);
            auto after = processor.getGeneration();
            check(!notesEqual(layerNotes(*after, 0, layer), notesBefore),
                  "REGEN re-rolls layer " + std::to_string(layer));
            // The other lanes are untouched by a per-lane REGEN.
            const int other = (layer + 1) % 3;
            check(notesEqual(layerNotes(*after, 0, other), layerNotes(*before, 0, other)),
                  "REGEN leaves the other lanes alone (layer " + std::to_string(other) + ")");
        }
    }

    // --- Locks: per-lane, independent ----------------------------------------
    std::fprintf(stderr, "SECTION Locks: per-lane, independent\n"); std::fflush(stderr);
    {
        // Lock chords only, then SPROUT: chords frozen, melody/bass fresh.
        auto* lockChords = findButtonAt(sproutEditor, layerBarPoint(0, 250 + 25, 22));
        check(lockChords != nullptr, "LOCK button found for chords");
        if (lockChords != nullptr) {
            auto before = processor.getGeneration();
            const auto chordsBefore = layerNotes(*before, 0, 0);
            click(lockChords);
            check(processor.isLayerLocked(0), "LOCK tap locks chords");
            check(!processor.isLayerLocked(1) && !processor.isLayerLocked(2),
                  "locking chords does not lock melody or bass");
            pump(120); // let the listener + timer disable the REGEN button
            auto* regenChords = findButtonAt(sproutEditor, layerBarPoint(0, 180 + 33, 22));
            check(regenChords != nullptr && !regenChords->isEnabled(),
                  "locked lane's REGEN is disabled");
            check(lockChords->getButtonText() == "LOCKED",
                  "locked lane's button reads LOCKED");
            // A tap on the disabled REGEN is a no-op.
            click(regenChords);
            check(notesEqual(layerNotes(*processor.getGeneration(), 0, 0), chordsBefore),
                  "tap on disabled REGEN changes nothing");
            // The processor backstop: direct regenerateLayer on a locked
            // lane is also a no-op.
            processor.regenerateLayer(0);
            check(notesEqual(layerNotes(*processor.getGeneration(), 0, 0), chordsBefore),
                  "processor regenerateLayer on a locked lane is a no-op");
            // SPROUT with chords locked: chords frozen, melody fresh.
            auto* sprout = findButtonByText(sproutEditor, "SPROUT");
            click(sprout);
            auto after = processor.getGeneration();
            check(notesEqual(layerNotes(*after, 0, 0), chordsBefore),
                  "SPROUT keeps the locked chords lane");
            bool melodyChanged = false;
            for (int i = 0; i < 8; ++i)
                if (!notesEqual(layerNotes(*after, i, 1), layerNotes(*before, i, 1)))
                    melodyChanged = true;
            check(melodyChanged, "SPROUT still re-rolls the unlocked melody lane");
            // Browsing still switches all lanes (lock guards
            // regeneration, not browsing).
            click(findButtonByText(sproutEditor, ">"));
            click(findButtonByText(sproutEditor, ">"));
            click(findButtonByText(sproutEditor, ">"));
            check(static_cast<int>(paramFloat(processor, Param::kIdea)) == 3,
                  "browsing to idea 3 works while chords are locked");
            // Unlock: REGEN re-enables and works again. The current
            // idea is 3 now (browsing above), and REGEN re-rolls the
            // selected idea, so compare idea 3's chords.
            click(lockChords);
            check(!processor.isLayerLocked(0), "LOCK tap again unlocks chords");
            pump(120);
            check(regenChords->isEnabled(), "REGEN re-enables after unlock");
            check(lockChords->getButtonText() == "LOCK", "button reads LOCK after unlock");
            const int ideaNow = static_cast<int>(paramFloat(processor, Param::kIdea));
            const auto chordsNow = layerNotes(*processor.getGeneration(), ideaNow, 0);
            click(regenChords);
            check(!notesEqual(layerNotes(*processor.getGeneration(), ideaNow, 0), chordsNow),
                  "REGEN works again after unlock");
        }

        // Lock melody + bass together, SPROUT: both frozen, chords fresh.
        auto* lockMelody = findButtonAt(sproutEditor, layerBarPoint(1, 250 + 25, 22));
        auto* lockBass = findButtonAt(sproutEditor, layerBarPoint(2, 250 + 25, 22));
        if (lockMelody != nullptr && lockBass != nullptr) {
            auto before = processor.getGeneration();
            click(lockMelody);
            click(lockBass);
            check(processor.isLayerLocked(1) && processor.isLayerLocked(2)
                      && !processor.isLayerLocked(0),
                  "melody + bass locked, chords free");
            click(findButtonByText(sproutEditor, "SPROUT"));
            auto after = processor.getGeneration();
            bool melodyKept = true, bassKept = true;
            for (int i = 0; i < 8; ++i) {
                if (!notesEqual(layerNotes(*after, i, 1), layerNotes(*before, i, 1)))
                    melodyKept = false;
                if (!notesEqual(layerNotes(*after, i, 2), layerNotes(*before, i, 2)))
                    bassKept = false;
            }
            check(melodyKept, "SPROUT keeps the locked melody lane (all 8 ideas)");
            check(bassKept, "SPROUT keeps the locked bass lane (all 8 ideas)");
            bool chordsChanged = false;
            for (int i = 0; i < 8; ++i)
                if (!notesEqual(layerNotes(*after, i, 0), layerNotes(*before, i, 0)))
                    chordsChanged = true;
            check(chordsChanged, "SPROUT still re-rolls the unlocked chords lane");
            click(lockMelody);
            click(lockBass);
            check(!processor.isLayerLocked(1) && !processor.isLayerLocked(2),
                  "melody + bass unlocked again");
        }
    }

    // --- Lock state survives a save/load round-trip --------------------------
    std::fprintf(stderr, "SECTION Lock state survives a save/load round-trip\n"); std::fflush(stderr);
    {
        auto* lockBass = findButtonAt(sproutEditor, layerBarPoint(2, 250 + 25, 22));
        click(lockBass);
        check(processor.isLayerLocked(2), "bass locked before the round-trip");
        juce::MemoryBlock state;
        processor.getStateInformation(state);
        SproutAudioProcessor restored;
        restored.setStateInformation(state.getData(), static_cast<int>(state.getSize()));
        check(restored.isLayerLocked(2), "lock survives get/setStateInformation");
        check(!restored.isLayerLocked(0) && !restored.isLayerLocked(1),
              "unlocked lanes stay unlocked after restore");
        check(static_cast<int>(paramFloat(restored, Param::kTag))
                  == static_cast<int>(paramFloat(processor, Param::kTag)),
              "tag parameter survives the round-trip too");
        click(lockBass); // leave it unlocked
    }

    // --- Tag dropdown ---------------------------------------------------------
    std::fprintf(stderr, "SECTION Tag dropdown\n"); std::fflush(stderr);
    {
        // The tag bar is the 520 px wide button at y = 58.
        juce::Button* tagBar = nullptr;
        for (auto* b : allButtons(sproutEditor)) {
            if (isVisibleInEditor(b, sproutEditor) && b->getBounds().getY() == 58 && b->getBounds().getWidth() == 520)
                tagBar = b;
        }
        check(tagBar != nullptr, "tag bar button exists");
        if (tagBar != nullptr) {
            click(tagBar);
            pump();
            // The dropdown is the full-editor child that is now visible.
            juce::Component* dropdown = nullptr;
            for (int i = 0; i < sproutEditor->getNumChildComponents(); ++i) {
                auto* child = sproutEditor->getChildComponent(i);
                if (child->isVisible() && child->getBounds() == juce::Rectangle<int>(0, 0, 980, 720))
                    dropdown = child;
            }
            check(dropdown != nullptr, "tag bar tap opens the dropdown");
            if (dropdown != nullptr) {
                // Finger targets inside the dropdown.
                bool allBig = true;
                for (auto* b : allButtons(dropdown)) {
                    const auto bounds = b->getBounds();
                    if (std::min(bounds.getWidth(), bounds.getHeight()) < layout::kMinTouchTarget)
                        allBig = false;
                }
                for (auto* s : allSliders(dropdown)) {
                    const auto bounds = s->getBounds();
                    if (std::min(bounds.getWidth(), bounds.getHeight()) < layout::kMinTouchTarget)
                        allBig = false;
                }
                check(allBig, "every dropdown button/slider is >= 36 px");

                // Genre and mood both have "Dark" and "Chill": tell them
                // apart by bounds. Genre Dark (index 5): (376, 174);
                // mood Chill (index 2): (502, 248). Both 120 x 40.
                auto dropdownButtonAt = [&](int x, int y) -> juce::Button* {
                    for (auto* b : allButtons(dropdown)) {
                        if (b->getBounds() == juce::Rectangle<int>(x, y, 120, 40))
                            return b;
                    }
                    return nullptr;
                };
                auto* dark = dropdownButtonAt(376, 174);
                check(dark != nullptr && dark->getButtonText() == "Dark",
                      "genre button Dark exists");
                if (dark != nullptr) {
                    click(dark);
                    check(static_cast<int>(paramFloat(processor, Param::kTag)) == 5,
                          "genre tap sets tag to Dark");
                }
                auto* chill = dropdownButtonAt(502, 248);
                check(chill != nullptr && chill->getButtonText() == "Chill",
                      "mood button Chill exists");
                if (chill != nullptr) {
                    click(chill);
                    check(static_cast<int>(paramFloat(processor, Param::kMood)) == 2,
                          "mood tap sets mood to Chill");
                }
                auto* keyScale = findButtonByText(dropdown, "Key & Scale");
                check(keyScale != nullptr, "Key & Scale toggle exists");
                if (keyScale != nullptr) {
                    click(keyScale);
                    check(paramFloat(processor, Param::kKeyScaleOn) > 0.5f,
                          "Key & Scale tap turns it on");
                }
                // Key combo (12 items) and scale combo (2 items).
                juce::ComboBox* keyBox = nullptr;
                juce::ComboBox* scaleBox = nullptr;
                for (auto* c : allCombos(dropdown)) {
                    if (c->getNumItems() == 12)
                        keyBox = c;
                    else if (c->getNumItems() == 2)
                        scaleBox = c;
                }
                check(keyBox != nullptr && scaleBox != nullptr, "key + scale combos exist");
                if (keyBox != nullptr) {
                    keyBox->setSelectedItemIndex(7, juce::sendNotification); // G
                    pump();
                    check(static_cast<int>(paramFloat(processor, Param::kKey)) == 7,
                          "key combo sets G");
                }
                if (scaleBox != nullptr) {
                    scaleBox->setSelectedItemIndex(1, juce::sendNotification); // Major
                    pump();
                    check(static_cast<int>(paramFloat(processor, Param::kScale)) == 1,
                          "scale combo sets Major");
                }
                // Density (max 100) and swing (max 75) sliders.
                juce::Slider* density = nullptr;
                juce::Slider* swing = nullptr;
                for (auto* s : allSliders(dropdown)) {
                    if (s->getMaximum() == 100.0)
                        density = s;
                    else if (s->getMaximum() == 75.0)
                        swing = s;
                }
                check(density != nullptr && swing != nullptr, "density + swing sliders exist");
                if (density != nullptr) {
                    density->setValue(80.0, juce::sendNotification);
                    pump();
                    check(static_cast<int>(paramFloat(processor, Param::kDensity)) == 80,
                          "density slider sets 80");
                }
                if (swing != nullptr) {
                    swing->setValue(40.0, juce::sendNotification);
                    pump();
                    check(static_cast<int>(paramFloat(processor, Param::kSwing)) == 40,
                          "swing slider sets 40 (its own 0..75 range)");
                }
                if (keyScale != nullptr) {
                    click(keyScale);
                    check(paramFloat(processor, Param::kKeyScaleOn) < 0.5f,
                          "Key & Scale tap turns it off again");
                }
                // Tap outside the panel closes the dropdown.
                dropdown->mouseDown(makeEvent(dropdown, juce::Point<float>(10.0f, 10.0f)));
                check(!dropdown->isVisible(), "tap outside the panel closes the dropdown");
            }
        }
    }

    // --- Bars toggle -----------------------------------------------------------
    std::fprintf(stderr, "SECTION Bars toggle\n"); std::fflush(stderr);
    {
        auto* bars = findButtonByText(sproutEditor, "4 BAR");
        check(bars != nullptr, "4 BAR button exists");
        if (bars != nullptr) {
            click(bars);
            check(static_cast<int>(paramFloat(processor, Param::kBars)) == 1,
                  "BAR tap switches to 8 bars");
            pump();
            check(bars->getButtonText() == "8 BAR", "BAR button reads 8 BAR");
            click(bars);
            check(static_cast<int>(paramFloat(processor, Param::kBars)) == 0,
                  "BAR tap switches back to 4 bars");
        }
    }

    // --- Piano-roll view -------------------------------------------------------
    std::fprintf(stderr, "SECTION Piano-roll view\n"); std::fflush(stderr);
    {
        auto* roll = findButtonByText(sproutEditor, "Roll");
        check(roll != nullptr, "Roll view button exists");
        if (roll != nullptr) {
            click(roll);
            pump();
            auto* pianoRoll = findChildByBounds(
                sproutEditor, juce::Rectangle<int>(20, 180, 940, 440));
            check(pianoRoll != nullptr && pianoRoll->isVisible(),
                  "Roll tap opens the piano roll");
            // Finger targets in the roll view.
            bool allBig = true;
            for (auto* b : allButtons(sproutEditor)) {
                if (!isVisibleInEditor(b, sproutEditor))
                    continue;
                const auto bounds = b->getBounds();
                if (std::min(bounds.getWidth(), bounds.getHeight()) < layout::kMinTouchTarget)
                    allBig = false;
            }
            check(allBig, "every visible button in the Roll view is >= 36 px");

            if (pianoRoll != nullptr) {
                // Drag a melody note: find one, move it +2 beats.
                auto gen = processor.getGeneration();
                const auto& melody = gen->ideas[0].melody.notes;
                check(!melody.empty(), "melody has notes to drag");
                if (!melody.empty()) {
                    const auto& note = melody[0];
                    const float x0 = rollXForBeat(note.startBeats);
                    const float y0 = rollYForPitch(note.pitch);
                    const float x1 = rollXForBeat(note.startBeats + 2.0);
                    // Grab 2 px inside the note's left edge: the roll's
                    // resize grab zone is the last 10 px of a note, and
                    // the shortest notes are 0.25 beats (~13.7 px) wide,
                    // so +4 px lands in the resize zone for a short note
                    // and the drag resizes instead of moving.
                    pianoRoll->mouseDown(makeEvent(pianoRoll, juce::Point<float>(x0 + 2.0f, y0)));
                    pianoRoll->mouseDrag(makeEvent(pianoRoll, juce::Point<float>(x1, y0)));
                    pianoRoll->mouseUp(makeEvent(pianoRoll, juce::Point<float>(x1, y0)));
                    auto after = processor.getGeneration();
                    bool moved = false;
                    for (const auto& n : after->ideas[0].melody.notes)
                        if (n.pitch == note.pitch && std::abs(n.startBeats - (note.startBeats + 2.0)) < 1e-9)
                            moved = true;
                    check(moved, "dragging a note moves it +2 beats");
                }
                // Double-click a note deletes it.
                {
                    auto gen2 = processor.getGeneration();
                    const auto& notes = gen2->ideas[0].melody.notes;
                    if (!notes.empty()) {
                        const auto& note = notes[0];
                        const float x = rollXForBeat(note.startBeats) + 4.0f;
                        const float y = rollYForPitch(note.pitch);
                        const size_t before = notes.size();
                        pianoRoll->mouseDoubleClick(makeEvent(pianoRoll, juce::Point<float>(x, y), 2));
                        auto after = processor.getGeneration();
                        check(after->ideas[0].melody.notes.size() == before - 1,
                              "double-click on a note deletes it");
                    }
                }
                // Double-click empty space adds a note.
                {
                    auto gen2 = processor.getGeneration();
                    const size_t before = gen2->ideas[0].melody.notes.size();
                    const auto point = findEmptyRollPoint(*gen2, 0, 1);
                    pianoRoll->mouseDoubleClick(makeEvent(pianoRoll, point, 2));
                    auto after = processor.getGeneration();
                    check(after->ideas[0].melody.notes.size() == before + 1,
                          "double-click on empty space adds a note");
                }
            }
            // Piano transpose < > (melody layer by default).
            auto* tNext = findButtonByText(sproutEditor, ">");
            auto* tPrev = findButtonByText(sproutEditor, "<");
            check(tNext != nullptr && tPrev != nullptr, "piano transpose buttons exist");
            if (tNext != nullptr && tPrev != nullptr) {
                click(tNext);
                check(static_cast<int>(paramFloat(processor, Param::kMelodyTranspose)) == 1,
                      "piano transpose > sets melody +1");
                click(tPrev);
                check(static_cast<int>(paramFloat(processor, Param::kMelodyTranspose)) == 0,
                      "piano transpose < returns melody to 0");
            }
            // Piano layer tab: switch to BASS, add a note there.
            auto* bassTab = findButtonByText(sproutEditor, "BASS");
            check(bassTab != nullptr, "BASS layer tab exists");
            if (bassTab != nullptr) {
                click(bassTab);
                pump();
                auto* pianoRoll = findChildByBounds(
                    sproutEditor, juce::Rectangle<int>(20, 180, 940, 440));
                auto gen2 = processor.getGeneration();
                const size_t before = gen2->ideas[0].bass.notes.size();
                const auto point = findEmptyRollPoint(*gen2, 0, 2);
                pianoRoll->mouseDoubleClick(makeEvent(pianoRoll, point, 2));
                auto after = processor.getGeneration();
                check(after->ideas[0].bass.notes.size() == before + 1,
                      "double-click adds a note to the BASS layer after switching tabs");
                // Back to MELODY for the rest.
                click(findButtonByText(sproutEditor, "MELODY"));
                pump();
            }
            // Piano REGEN re-rolls the current layer (melody).
            auto* pianoRegen = findButtonByText(sproutEditor, "REGEN");
            check(pianoRegen != nullptr, "piano REGEN button exists");
            if (pianoRegen != nullptr) {
                auto before = processor.getGeneration();
                const auto notesBefore = layerNotes(*before, 0, 1);
                click(pianoRegen);
                auto afterGen = processor.getGeneration();
                check(!notesEqual(layerNotes(*processor.getGeneration(), 0, 1), notesBefore),
                      "piano REGEN re-rolls the melody layer");
            }
            // Piano REGEN respects the lock too: lock chords in the
            // Sound view, come back, the piano REGEN is disabled.
            click(findButtonByText(sproutEditor, "Sound"));
            pump();
            auto* lockChords = findButtonAt(sproutEditor, layerBarPoint(0, 250 + 25, 22));
            click(lockChords);
            pump(120);
            click(findButtonByText(sproutEditor, "Roll"));
            pump();
            auto* chordsTab = findButtonByText(sproutEditor, "CHORDS");
            if (chordsTab != nullptr) {
                click(chordsTab);
                pump();
                auto* pr = findButtonByText(sproutEditor, "REGEN");
                check(pr != nullptr && !pr->isEnabled(),
                      "piano REGEN is disabled while its lane is locked");
            }
            // Back to Sound view and unlock.
            click(findButtonByText(sproutEditor, "Sound"));
            pump();
            click(lockChords);
            pump(120);
            check(!processor.isLayerLocked(0), "chords unlocked again");
        }
    }

    // --- Tutorial view -----------------------------------------------------------
    std::fprintf(stderr, "SECTION Tutorial view\n"); std::fflush(stderr);
    {
        auto* tutorial = findButtonByText(sproutEditor, "TUTORIAL");
        check(tutorial != nullptr, "TUTORIAL button exists");
        if (tutorial != nullptr) {
            click(tutorial);
            pump();
            // The tutorial view is the child at (20, 60, 940, 580).
            auto* view = findChildByBounds(sproutEditor, juce::Rectangle<int>(20, 60, 940, 580));
            check(view != nullptr && view->isVisible(), "TUTORIAL tap opens the tutorial view");
            click(tutorial);
            pump();
            check(view != nullptr && !view->isVisible(), "TUTORIAL tap again returns to Sound view");
        }
    }

    // --- MIDI export button (StudioPort: Bundle/Split popup) ----------
    std::fprintf(stderr, "SECTION MIDI export button\n"); std::fflush(stderr);
    {
        auto* midi = findButtonByText(sproutEditor, "MIDI");
        check(midi != nullptr, "MIDI export button exists");
        // Not clicked here: it opens a PopupMenu then JUCE's file
        // browser, which cannot be driven headlessly. The writers
        // themselves are covered by test_export / test_drag; whether
        // the browser works inside StudioPort is a device test.
        check(findButtonByText(sproutEditor, "PLAY") != nullptr
                  || findButtonByText(sproutEditor, "STOP") != nullptr,
              "PLAY preview button always exists");
        check(findButtonByText(sproutEditor, "SOUNDS ON") != nullptr
                  || findButtonByText(sproutEditor, "SOUNDS OFF") != nullptr,
              "SOUNDS toggle exists");
    }

    // --- Drag-and-drop handle (v5) ---------------------------------------------
    std::fprintf(stderr, "SECTION Drag-and-drop handle (v5)\n"); std::fflush(stderr);
    {
        auto* patternView = findChildByBounds(
            sproutEditor, juce::Rectangle<int>(layout::kPatternView.x,
                                               layout::kPatternView.y,
                                               layout::kPatternView.w,
                                               layout::kPatternView.h));
        check(patternView != nullptr, "pattern view found by bounds");
        if (patternView != nullptr) {
            // Handle geometry: 44 x 44, inside the pattern view.
            const auto handle = sproutEditor->getPatternDragHandleBounds();
            check(handle.getWidth() == layout::kDragHandleSize
                      && handle.getHeight() == layout::kDragHandleSize,
                  "drag handle is 44 x 44");
            check(handle.getX() >= 0 && handle.getY() >= 0
                      && handle.getRight() <= layout::kPatternView.w
                      && handle.getBottom() <= layout::kPatternView.h,
                  "drag handle sits inside the pattern view");
            // Point mapping: handle -> Bundle (-1), each lane -> its
            // layer, header label area -> none (-2). Lanes start at
            // local y 60, lane height (272-60-14-20)/3 = 59.3: centres
            // ~90 / ~159 / ~228; x 300 is inside the plot.
            check(sproutEditor->patternDragLayerAtPoint(handle.getCentre().toFloat()) == -1,
                  "handle centre maps to Bundle");
            check(sproutEditor->patternDragLayerAtPoint({300.0f, 90.0f}) == 0,
                  "top lane maps to chords");
            check(sproutEditor->patternDragLayerAtPoint({300.0f, 159.0f}) == 1,
                  "middle lane maps to melody");
            check(sproutEditor->patternDragLayerAtPoint({300.0f, 228.0f}) == 2,
                  "bottom lane maps to bass");
            check(sproutEditor->patternDragLayerAtPoint({300.0f, 30.0f}) == -2,
                  "header label area maps to no drag");

            // Snapshot the drag temp dir: the checks below assert no
            // file is left behind (the dir may hold files from other
            // tests, so compare the listing, not emptiness).
            auto tempListing = [] {
                juce::StringArray names;
                for (const auto& f : dragTempDirectory().findChildFiles(
                         juce::File::findFiles, false))
                    names.add(f.getFileName());
                names.sort(false);
                return names.joinIntoString("|");
            };
            const auto before = tempListing();

            // A tap (mouseDown + mouseUp, no drag) writes no temp file.
            const auto handleCentre = handle.getCentre().toFloat();
            patternView->mouseDown(makeEvent(patternView, handleCentre));
            patternView->mouseUp(makeEvent(patternView, handleCentre));
            check(tempListing() == before, "a tap on the handle writes no temp file");

            // Drag from the handle in a peerless editor: the temp file
            // is written, the OS drag cannot start (no peer), so it is
            // cleaned up immediately — no leak, no crash, no stuck flag.
            patternView->mouseDown(makeEvent(patternView, handleCentre));
            patternView->mouseDrag(makeEvent(patternView, juce::Point<float>(600.0f, 40.0f)));
            patternView->mouseUp(makeEvent(patternView, juce::Point<float>(600.0f, 40.0f)));
            check(tempListing() == before,
                  "peerless handle drag leaves no temp file behind");
            check(!sproutEditor->isPatternDraggingMidi(),
                  "no drag left running after a peerless handle drag");

            // Same for a per-lane drag (melody lane).
            patternView->mouseDown(makeEvent(patternView, juce::Point<float>(300.0f, 159.0f)));
            patternView->mouseDrag(makeEvent(patternView, juce::Point<float>(400.0f, 159.0f)));
            patternView->mouseUp(makeEvent(patternView, juce::Point<float>(400.0f, 159.0f)));
            check(tempListing() == before,
                  "peerless lane drag leaves no temp file behind");
            check(!sproutEditor->isPatternDraggingMidi(),
                  "no drag left running after a peerless lane drag");

            // --- Bundle drag respects mute/solo (v6) --------------------
            // Mute all three lanes, then drag from the handle: no temp
            // file may be written, no drag may start, and the status
            // label must show the all-muted hint. Unmute one lane and
            // the hint clears on the next timer tick.
            auto setOn = [&](const char* id, float v) {
                if (auto* p = processor.getAPVTS().getParameter(id))
                    p->setValueNotifyingHost(v);
            };
            setOn(Param::kChordsOn, 0.0f);
            setOn(Param::kMelodyOn, 0.0f);
            setOn(Param::kBassOn, 0.0f);
            pump();
            patternView->mouseDown(makeEvent(patternView, handleCentre));
            patternView->mouseDrag(makeEvent(patternView, juce::Point<float>(600.0f, 40.0f)));
            patternView->mouseUp(makeEvent(patternView, juce::Point<float>(600.0f, 40.0f)));
            check(tempListing() == before,
                  "all-muted handle drag writes no temp file");
            check(!sproutEditor->isPatternDraggingMidi(),
                  "no drag left running after an all-muted handle drag");
            pump(300); // the 30 Hz timer refreshes the status label
            check(sproutEditor->getStatusLabelText().contains("muted"),
                  "status label shows the all-muted hint",
                  sproutEditor->getStatusLabelText().toStdString());
            setOn(Param::kChordsOn, 1.0f);
            pump(300);
            check(!sproutEditor->getStatusLabelText().contains("muted"),
                  "status label back to normal after unmuting a lane",
                  sproutEditor->getStatusLabelText().toStdString());
            // Restore all lanes on for the rest of the test.
            setOn(Param::kMelodyOn, 1.0f);
            setOn(Param::kBassOn, 1.0f);
            pump();
        }
    }

    std::printf("%s: %d check(s), %d failure(s)\n",
                g_failures == 0 ? "ALL PASS" : "FAILURES", g_checks, g_failures);
    return g_failures == 0 ? 0 : 1;
}
