// test_v7.cpp — key picker test for Sprout v7.
// Needs JUCE + a display: run under xvfb-run on Linux.
//   cmake -S Tests -B build-tests && cmake --build build-tests
//   xvfb-run -a ctest --test-dir build-tests -R v7 --output-on-failure
//
// v6 audit finding: the bottom bar's "C Minor" was a plain Label —
// not tappable at all — and the real key/scale controls were buried
// in the tag dropdown behind an OFF-by-default toggle, with no
// regeneration on change (a key pick only took effect at the next
// SPROUT press). v7 replaces the label with a real 44 px button
// ("KEY  C minor  v") that opens an in-editor picker (all 12 keys x
// major/minor + a "Random key" row); picking a key turns Key & Scale
// ON and regenerates the current 8 ideas in the new key from the
// SAME seed, so the ideas keep their shape and names — only the
// pitches move. Locked lanes stay frozen exactly as they are.
//
// This file constructs the real processor + editor and drives the
// real UI: the key button, the picker entries, the Random row, and
// outside-tap dismiss. Conformance rule for (c): a note conforms if
// its pitch class is in the chosen scale OR in that bar's chord
// pitch classes — the established v3 rule (tags like 90s Rap use a
// major V chord in a minor key, so chord tones can be non-diatonic
// by design; melody on-beat notes may also lean to chord tones).

#include "EditorLayout.h"
#include "PluginParameters.h"
#include "SproutAudioProcessor.h"
#include "SproutEditor.h"

#include <algorithm>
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

// Visible within the editor tree: the component's own flag AND every
// ancestor's flag up to (excluding) the editor root.
bool isVisibleInEditor(juce::Component* c, juce::Component* editor) {
    for (auto* p = c; p != nullptr && p != editor; p = p->getParentComponent())
        if (!p->isVisible())
            return false;
    return true;
}

juce::MouseEvent makeEvent(juce::Component* target, juce::Point<float> pos,
                           int clicks = 1) {
    auto source = juce::Desktop::getInstance().getMainMouseSource();
    const auto now = juce::Time::getCurrentTime();
    return juce::MouseEvent(source, pos, juce::ModifierKeys(), 1.0f,
                            0.0f, 0.0f, 0.0f, 0.0f, target, target, now, pos, now,
                            clicks, false);
}

// The key button: the only visible TextButton whose text starts "KEY".
juce::TextButton* findKeyButton(juce::Component* editor) {
    for (auto* b : allButtons(editor)) {
        if (!isVisibleInEditor(b, editor))
            continue;
        auto* tb = dynamic_cast<juce::TextButton*>(b);
        if (tb != nullptr && tb->getButtonText().startsWith("KEY"))
            return tb;
    }
    return nullptr;
}

// One picker entry, by its exact text ("C Major", "F# Minor", ...).
juce::ToggleButton* findPickerEntry(juce::Component* picker,
                                    const juce::String& text) {
    std::vector<juce::Component*> all;
    collectAll(picker, all);
    for (auto* c : all)
        if (auto* t = dynamic_cast<juce::ToggleButton*>(c))
            if (t->getButtonText() == text)
                return t;
    return nullptr;
}

// All 24 key entries + the Random row, as visible buttons in the picker.
std::vector<juce::Button*> pickerButtons(juce::Component* picker) {
    std::vector<juce::Component*> all;
    collectAll(picker, all);
    std::vector<juce::Button*> buttons;
    for (auto* c : all)
        if (auto* b = dynamic_cast<juce::Button*>(c))
            buttons.push_back(b);
    return buttons;
}

// Open the picker through the real key button (and leave it open).
void openPicker(SproutEditor* editor) {
    auto* keyButton = findKeyButton(editor);
    check(keyButton != nullptr, "key button found to open picker");
    if (keyButton == nullptr)
        return;
    click(keyButton);
    check(editor->isKeyPickerVisible(), "key button tap opens the picker");
}

// Pick a key through the real picker entry, then let the 30 Hz timer
// catch up so the button text and cards refresh.
void pickKey(SproutEditor* editor, const juce::String& text) {
    auto* entry = findPickerEntry(editor->getKeyPickerComponent(), text);
    check(entry != nullptr, "picker entry exists",
          std::string("entry ") + text.toStdString());
    if (entry == nullptr)
        return;
    click(entry);
    pump(150);
    check(!editor->isKeyPickerVisible(), "picker dismisses on selection",
          std::string("picked ") + text.toStdString());
}

// Does every note in every idea conform to (rootPc, scale)? A note
// conforms if its pitch class is in the scale, or in that bar's chord
// pitch classes (see the file header for why both count).
bool generationConforms(const Generation& gen, int rootPc, int scale) {
    const auto scalePcs = scaleIntervals(scale);
    for (int idea = 0; idea < Generation::kNumIdeas; ++idea) {
        const Idea& current = gen.ideas[static_cast<size_t>(idea)];
        const Layer* layers[3] = {&current.chords, &current.melody, &current.bass};
        for (int layer = 0; layer < 3; ++layer) {
            for (const auto& n : layers[layer]->notes) {
                const int pc = ((n.pitch - rootPc) % 12 + 12) % 12;
                if (std::find(scalePcs.begin(), scalePcs.end(), pc) != scalePcs.end())
                    continue;
                const int bar = static_cast<int>(n.startBeats / 4.0);
                const auto chordPcs = chordPitchClasses(gen.settings, bar);
                if (std::find(chordPcs.begin(), chordPcs.end(), pc) != chordPcs.end())
                    continue;
                return false;
            }
        }
    }
    return true;
}

int generationNoteCount(const Generation& gen) {
    int count = 0;
    for (int idea = 0; idea < Generation::kNumIdeas; ++idea) {
        const Idea& current = gen.ideas[static_cast<size_t>(idea)];
        count += static_cast<int>(current.chords.notes.size()
                                  + current.melody.notes.size()
                                  + current.bass.notes.size());
    }
    return count;
}

std::vector<int> ideaMelodyPitches(const Generation& gen, int idea) {
    std::vector<int> pitches;
    for (const auto& n : gen.ideas[static_cast<size_t>(idea)].melody.notes)
        pitches.push_back(n.pitch);
    return pitches;
}

std::vector<std::string> ideaNames(const Generation& gen) {
    std::vector<std::string> names;
    for (int i = 0; i < Generation::kNumIdeas; ++i)
        names.push_back(ideaName(gen.ideas[static_cast<size_t>(i)].seed));
    return names;
}

std::vector<Note> ideaLayerNotes(const Generation& gen, int idea, int layer) {
    const Idea& current = gen.ideas[static_cast<size_t>(idea)];
    const Layer* layers[3] = {&current.chords, &current.melody, &current.bass};
    return layers[layer]->notes;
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
    pump(150);

    // --- (a) The key control is a real button, >= 44 px ------------------
    std::fprintf(stderr, "SECTION key button is a real button\n"); std::fflush(stderr);
    {
        auto* keyButton = findKeyButton(sproutEditor);
        check(keyButton != nullptr, "key button exists and is a TextButton");
        if (keyButton != nullptr) {
            const auto bounds = keyButton->getBounds();
            check(std::min(bounds.getWidth(), bounds.getHeight()) >= 44,
                  "key button tap target is >= 44 px",
                  std::to_string(bounds.getWidth()) + "x"
                      + std::to_string(bounds.getHeight()));
            check(bounds.getHeight() == 44, "key button is 44 px tall");
            // It reads as a picker: caption + current value + chevron.
            const auto text = keyButton->getButtonText();
            check(text.startsWith("KEY") && text.endsWith("v"),
                  "key button shows KEY + value + chevron", text.toStdString());
            auto gen = processor.getGeneration();
            check(gen != nullptr, "generation exists for key text check");
            if (gen) {
                const juce::String expected = juce::String(keyName(gen->settings.rootPc))
                    + " " + scaleName(gen->settings.scale);
                check(text.contains(expected),
                      "key button shows the current key", text.toStdString());
            }
            // The old plain label is gone: no Label sits at its old bounds.
            bool oldLabelGone = true;
            std::vector<juce::Component*> all;
            collectAll(sproutEditor, all);
            for (auto* c : all)
                if (dynamic_cast<juce::Label*>(c) != nullptr
                    && c->getBounds() == juce::Rectangle<int>(740, 630, 120, 20))
                    oldLabelGone = false;
            check(oldLabelGone, "old key label (740,630,120,20) is gone");
            // The label-fits rule (v4): the button text fits inside it.
            auto& lf = sproutEditor->getLookAndFeel();
            const auto font = lf.getTextButtonFont(*keyButton, keyButton->getHeight());
            const int textW = juce::GlyphArrangement::getStringWidthInt(font, text);
            check(textW + 8 <= keyButton->getWidth(),
                  "key button text fits inside the button",
                  std::to_string(textW + 8) + " px in "
                      + std::to_string(keyButton->getWidth()) + " px");
        }
    }

    // --- (b) The picker lists all 12 keys x major/minor ------------------
    std::fprintf(stderr, "SECTION picker lists all keys\n"); std::fflush(stderr);
    {
        openPicker(sproutEditor);
        auto* picker = sproutEditor->getKeyPickerComponent();
        auto buttons = pickerButtons(picker);
        // 24 key entries (ToggleButtons) + Random + close X.
        int keyEntries = 0;
        bool randomFound = false;
        bool closeFound = false;
        bool allBig = true;
        std::string smallest;
        for (auto* b : buttons) {
            if (auto* t = dynamic_cast<juce::ToggleButton*>(b)) {
                ++keyEntries;
                if (std::min(t->getWidth(), t->getHeight()) < 36) {
                    allBig = false;
                    smallest = t->getButtonText().toStdString();
                }
            } else if (b->getButtonText().startsWith("Random key")) {
                randomFound = true;
                if (std::min(b->getWidth(), b->getHeight()) < 36) {
                    allBig = false;
                    smallest = "Random key";
                }
            } else if (b->getButtonText() == "X") {
                closeFound = true;
            }
        }
        check(keyEntries == 24, "picker has 24 key entries",
              std::to_string(keyEntries) + " found");
        check(allBig, "every picker entry is >= 36 px", smallest);
        check(randomFound, "picker has a Random key row");
        check(closeFound, "picker has a close button");
        // Every key x scale is present, exactly once.
        bool allPresent = true;
        for (int key = 0; key < 12; ++key) {
            for (int scale = 0; scale < 2; ++scale) {
                const juce::String text = juce::String(keyName(key)) + " "
                    + scaleName(scale);
                if (findPickerEntry(picker, text) == nullptr)
                    allPresent = false;
            }
        }
        check(allPresent, "picker lists all 12 keys x major/minor");
        // The current key is highlighted — or nothing is, when Key &
        // Scale is OFF (Random): the initial state is OFF, so 0
        // highlighted is correct there.
        auto gen = processor.getGeneration();
        int highlighted = 0;
        std::string highlightedText;
        for (auto* b : buttons)
            if (auto* t = dynamic_cast<juce::ToggleButton*>(b))
                if (t->getToggleState()) {
                    ++highlighted;
                    highlightedText = t->getButtonText().toStdString();
                }
        if (paramFloat(processor, Param::kKeyScaleOn) > 0.5f) {
            check(highlighted == 1, "exactly one picker entry is highlighted",
                  std::to_string(highlighted) + " highlighted");
            if (gen) {
                const juce::String expected =
                    juce::String(keyName(gen->settings.rootPc))
                    + " " + scaleName(gen->settings.scale);
                check(highlightedText == expected.toStdString(),
                      "highlighted entry is the current key", highlightedText);
            }
        } else {
            check(highlighted == 0,
                  "no picker entry highlighted while Key & Scale is OFF",
                  std::to_string(highlighted) + " highlighted");
        }
        // Outside-tap dismiss: a tap outside the panel closes it.
        picker->mouseDown(makeEvent(picker, juce::Point<float>(100.0f, 100.0f)));
        pump();
        check(!sproutEditor->isKeyPickerVisible(),
              "picker dismisses on tapping outside");
    }

    // --- (c)+(d) Picking a key re-keys the ideas, same seed --------------
    std::fprintf(stderr, "SECTION picking a key re-keys the ideas\n"); std::fflush(stderr);
    {
        auto genBefore = processor.getGeneration();
        check(genBefore != nullptr, "generation exists before re-key");
        const auto namesBefore = genBefore ? ideaNames(*genBefore)
                                           : std::vector<std::string>{};
        const auto melodyBefore = genBefore ? ideaMelodyPitches(*genBefore, 0)
                                            : std::vector<int>{};
        check(!melodyBefore.empty(), "idea 0 has melody notes before re-key");

        // Several keys, both major and minor.
        struct KeyPick { int key; int scale; const char* text; };
        const KeyPick picks[] = {
            {6, kScaleMajor, "F# Major"},
            {3, kScaleMinor, "D# Minor"},
            {9, kScaleMajor, "A Major"},
            {11, kScaleMinor, "B Minor"},
            {0, kScaleMinor, "C Minor"},
        };
        for (const auto& pick : picks) {
            openPicker(sproutEditor);
            pickKey(sproutEditor, pick.text);
            check(paramFloat(processor, Param::kKeyScaleOn) > 0.5f,
                  "picking a key turns Key & Scale ON",
                  std::string("picked ") + pick.text);
            check(static_cast<int>(paramFloat(processor, Param::kKey)) == pick.key,
                  "key parameter is the picked key",
                  std::string("picked ") + pick.text);
            check(static_cast<int>(paramFloat(processor, Param::kScale)) == pick.scale,
                  "scale parameter is the picked scale",
                  std::string("picked ") + pick.text);
            auto gen = processor.getGeneration();
            check(gen != nullptr, "generation exists after re-key",
                  std::string("picked ") + pick.text);
            if (!gen)
                continue;
            check(gen->settings.rootPc == pick.key
                      && gen->settings.scale == pick.scale,
                  "generation settings are the picked key/scale",
                  std::string("picked ") + pick.text);
            check(generationNoteCount(*gen) > 0,
                  "re-keyed generation still has notes (non-vacuous)",
                  std::string("picked ") + pick.text);
            check(generationConforms(*gen, pick.key, pick.scale),
                  "all notes in the new key/scale",
                  std::string("picked ") + pick.text);
            // The key button shows the new key immediately.
            const auto buttonText = sproutEditor->getKeyButtonText();
            check(buttonText.contains(juce::String(pick.text)),
                  "key button updates to the picked key",
                  buttonText.toStdString());
            // Same seed: the idea names are unchanged (shape kept).
            check(ideaNames(*gen) == namesBefore,
                  "idea names unchanged after re-key (same seed)",
                  std::string("picked ") + pick.text);
            // The dropdown path agrees: its toggle is on and its
            // combos show the picked key/scale (same parameters).
            std::vector<juce::Component*> all;
            collectAll(sproutEditor, all);
            juce::ComboBox* keyBox = nullptr;
            juce::ComboBox* scaleBox = nullptr;
            for (auto* c : all) {
                if (auto* combo = dynamic_cast<juce::ComboBox*>(c)) {
                    if (combo->getNumItems() == 12)
                        keyBox = combo;
                    else if (combo->getNumItems() == 2)
                        scaleBox = combo;
                }
            }
            check(keyBox != nullptr && scaleBox != nullptr,
                  "dropdown key + scale combos exist",
                  std::string("picked ") + pick.text);
            if (keyBox != nullptr)
                check(keyBox->getSelectedId() == pick.key + 1,
                      "dropdown key combo agrees with the picker",
                      std::string("picked ") + pick.text);
            if (scaleBox != nullptr)
                check(scaleBox->getSelectedId() == pick.scale + 1,
                      "dropdown scale combo agrees with the picker",
                      std::string("picked ") + pick.text);
        }

        // (d) The pitches actually changed (not a vacuous re-key).
        auto genAfter = processor.getGeneration();
        check(genAfter != nullptr, "generation exists for pitch-change check");
        if (genAfter) {
            const auto melodyAfter = ideaMelodyPitches(*genAfter, 0);
            check(!melodyAfter.empty(), "idea 0 has melody notes after re-key");
            check(melodyAfter != melodyBefore,
                  "selected idea's pitches change when the key changes");
            int changed = 0;
            for (size_t i = 0; i < melodyBefore.size() && i < melodyAfter.size(); ++i)
                if (melodyBefore[i] != melodyAfter[i])
                    ++changed;
            check(changed > 0, "at least one melody pitch moved",
                  std::to_string(changed) + " of "
                      + std::to_string(melodyBefore.size()) + " moved");
        }
    }

    // --- Locked lanes stay frozen on a re-key ----------------------------
    std::fprintf(stderr, "SECTION locked lanes stay frozen on re-key\n"); std::fflush(stderr);
    {
        auto genBefore = processor.getGeneration();
        check(genBefore != nullptr, "generation exists before lock re-key");
        std::vector<std::vector<Note>> melodyBefore;
        if (genBefore)
            for (int i = 0; i < Generation::kNumIdeas; ++i)
                melodyBefore.push_back(ideaLayerNotes(*genBefore, i, 1));
        const int oldKey = genBefore ? genBefore->settings.rootPc : 0;
        const int oldScale = genBefore ? genBefore->settings.scale : 0;

        processor.setLayerLocked(1, true); // lock melody
        pump();
        check(processor.isLayerLocked(1), "melody lane locked");

        openPicker(sproutEditor);
        pickKey(sproutEditor, "G Major");
        auto gen = processor.getGeneration();
        check(gen != nullptr, "generation exists after locked re-key");
        if (gen) {
            bool melodyFrozen = true;
            for (int i = 0; i < Generation::kNumIdeas; ++i)
                if (ideaLayerNotes(*gen, i, 1) != melodyBefore[static_cast<size_t>(i)])
                    melodyFrozen = false;
            check(melodyFrozen,
                  "locked melody lane is byte-identical after re-key");
            check(generationConforms(*gen, 7, kScaleMajor) == false,
                  "generation as a whole is NOT all in the new key (locked lane kept old key)",
                  "locked melody still in the old key by design");
            // The unlocked lanes did re-key: chords conform to G major.
            bool chordsConform = true;
            const auto scalePcs = scaleIntervals(kScaleMajor);
            for (int idea = 0; idea < Generation::kNumIdeas; ++idea) {
                for (const auto& n : ideaLayerNotes(*gen, idea, 0)) {
                    const int pc = ((n.pitch - 7) % 12 + 12) % 12;
                    if (std::find(scalePcs.begin(), scalePcs.end(), pc)
                            == scalePcs.end()) {
                        const int bar = static_cast<int>(n.startBeats / 4.0);
                        const auto chordPcs = chordPitchClasses(gen->settings, bar);
                        if (std::find(chordPcs.begin(), chordPcs.end(), pc)
                            == chordPcs.end())
                            chordsConform = false;
                    }
                }
            }
            check(chordsConform, "unlocked chords lane re-keyed to G major");
            // The locked melody still conforms to the OLD key.
            bool melodyOldKey = true;
            const auto oldScalePcs = scaleIntervals(oldScale);
            for (int idea = 0; idea < Generation::kNumIdeas; ++idea) {
                for (const auto& n : ideaLayerNotes(*gen, idea, 1)) {
                    const int pc = ((n.pitch - oldKey) % 12 + 12) % 12;
                    if (std::find(oldScalePcs.begin(), oldScalePcs.end(), pc)
                            == oldScalePcs.end()) {
                        const int bar = static_cast<int>(n.startBeats / 4.0);
                        // Chord pcs are from the NEW generation settings;
                        // a frozen melody note only needs the old scale.
                        juce::ignoreUnused(bar);
                        melodyOldKey = false;
                    }
                }
            }
            check(melodyOldKey, "locked melody still in the old key/scale");
        }
        processor.setLayerLocked(1, false);
        pump();
        check(!processor.isLayerLocked(1), "melody lane unlocked again");
    }

    // --- A mood that forces the other scale does not override the pick ---
    std::fprintf(stderr, "SECTION mood does not override the picked scale\n"); std::fflush(stderr);
    {
        // Happy forces major: picking a minor key resets the mood.
        if (auto* p = processor.getAPVTS().getParameter(Param::kMood))
            p->setValueNotifyingHost(p->convertTo0to1(4.0f)); // Happy
        pump();
        check(static_cast<int>(paramFloat(processor, Param::kMood)) == 4,
              "mood set to Happy");
        openPicker(sproutEditor);
        pickKey(sproutEditor, "E Minor");
        check(static_cast<int>(paramFloat(processor, Param::kMood)) == 0,
              "picking minor with Happy mood resets the mood to None");
        auto gen = processor.getGeneration();
        check(gen != nullptr, "generation exists after mood reset");
        if (gen)
            check(generationConforms(*gen, 4, kScaleMinor),
                  "notes are in E minor, not Happy-forced major");
        // Sad forces minor: picking a major key resets the mood.
        if (auto* p = processor.getAPVTS().getParameter(Param::kMood))
            p->setValueNotifyingHost(p->convertTo0to1(5.0f)); // Sad
        pump();
        openPicker(sproutEditor);
        pickKey(sproutEditor, "D Major");
        check(static_cast<int>(paramFloat(processor, Param::kMood)) == 0,
              "picking major with Sad mood resets the mood to None");
        gen = processor.getGeneration();
        if (gen)
            check(generationConforms(*gen, 2, kScaleMajor),
                  "notes are in D major, not Sad-forced minor");
    }

    // --- Random key row ----------------------------------------------------
    std::fprintf(stderr, "SECTION Random key row\n"); std::fflush(stderr);
    {
        check(paramFloat(processor, Param::kKeyScaleOn) > 0.5f,
              "Key & Scale is ON before Random");
        openPicker(sproutEditor);
        juce::Button* randomButton = nullptr;
        for (auto* b : pickerButtons(sproutEditor->getKeyPickerComponent()))
            if (b->getButtonText().startsWith("Random key"))
                randomButton = b;
        check(randomButton != nullptr, "Random key button found");
        if (randomButton != nullptr) {
            click(randomButton);
            pump(150);
        }
        check(!sproutEditor->isKeyPickerVisible(),
              "picker dismisses on Random key");
        check(paramFloat(processor, Param::kKeyScaleOn) < 0.5f,
              "Random key turns Key & Scale OFF");
        auto gen = processor.getGeneration();
        check(gen != nullptr && generationNoteCount(*gen) > 0,
              "generation still has notes after Random key");
        if (gen) {
            // The button still shows the (now seed-derived) key.
            const auto buttonText = sproutEditor->getKeyButtonText();
            const juce::String expected = juce::String(keyName(gen->settings.rootPc))
                + " " + scaleName(gen->settings.scale);
            check(buttonText.contains(expected),
                  "key button shows the seed-derived key after Random",
                  buttonText.toStdString());
            check(generationConforms(*gen, gen->settings.rootPc, gen->settings.scale),
                  "notes conform to the seed-derived key/scale");
        }
        // No entry highlighted while Random is active.
        openPicker(sproutEditor);
        int highlighted = 0;
        for (auto* b : pickerButtons(sproutEditor->getKeyPickerComponent()))
            if (auto* t = dynamic_cast<juce::ToggleButton*>(b))
                if (t->getToggleState())
                    ++highlighted;
        check(highlighted == 0, "no picker entry highlighted when Random is active");
        sproutEditor->getKeyPickerComponent()->mouseDown(
            makeEvent(sproutEditor->getKeyPickerComponent(),
                      juce::Point<float>(100.0f, 100.0f)));
        pump();
    }

    std::printf("FAILURES: %d check(s), %d failure(s)\n", g_checks, g_failures);
    return g_failures == 0 ? 0 : 1;
}
