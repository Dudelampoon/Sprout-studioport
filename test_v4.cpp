// test_v4.cpp — unit tests for Sprout v4 behaviour (no JUCE).
// Run: cmake -S Tests -B build-tests && cmake --build build-tests
//      && ctest --test-dir build-tests --output-on-failure
//
// Covers: idea names, mood modifiers, piano-roll edit ops (add /
// move / delete / resize + scale snapping), Key & Scale toggle gating
// (resolveSettings), the X ASSIGN CC model (CcAssign.h) and its
// tap-to-cycle list, the per-lane lock helper (applyLayerLocks), and
// the v4 editor layout geometry (EditorLayout.h): the MIDI section is
// the centrepiece and is larger than the compact X/Y pad, and every
// tappable control meets the 36 px minimum finger target. Bundle vs
// Split MIDI export is covered by test_export.cpp (needs JUCE); the
// live editor wiring (every button/switch/slider actually changing
// state) is covered by test_editor.cpp (needs JUCE + a display).
// (v3's X ASSIGN sliders are gone in v4 — replaced by tap-to-cycle
// buttons; their tests were deleted, not moved.)

#include "CcAssign.h"
#include "EditorLayout.h"
#include "IdeaGenerator.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <set>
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

GenerationSettings baseSettings() {
    GenerationSettings s;
    s.tag = kTagTrap;
    s.mood = kMoodNone;
    s.rootPc = 0; // C
    s.scale = kScaleMinor;
    s.keyScaleOn = true;
    s.bars = 4;
    s.density = 0.6f;
    s.swing = 0.0f;
    return s;
}

bool pitchInScale(int pitch, int rootPc, int scale) {
    const auto intervals = scaleIntervals(scale);
    const int rel = ((pitch - rootPc) % 12 + 12) % 12;
    for (int iv : intervals)
        if (iv == rel)
            return true;
    return false;
}

} // namespace

int main() {
    // --- Idea names -------------------------------------------------------
    {
        const std::string a = ideaName(12345);
        const std::string b = ideaName(12345);
        const std::string c = ideaName(99999);
        check(a == b, "ideaName deterministic for the same seed", a);
        check(a != c, "ideaName differs across seeds", a + " vs " + c);
        check(a.find(' ') != std::string::npos, "ideaName has two words", a);
        std::set<std::string> names;
        for (int i = 0; i < 8; ++i)
            names.insert(ideaName(1000 + i * 7919));
        check(names.size() >= 7, "idea names mostly distinct across 8 seeds");
    }

    // --- Mood modifiers (behavioural, through generateIdeas) -------------
    {
        // Happy forces major even when the picked scale is minor.
        GenerationSettings s = baseSettings();
        s.scale = kScaleMinor;
        s.mood = kMoodHappy;
        const Generation gen = generateIdeas(s, 4242);
        bool allMajor = true;
        for (const auto& idea : gen.ideas)
            for (const auto& n : idea.melody.notes)
                if (!pitchInScale(n.pitch, s.rootPc, kScaleMajor))
                    allMajor = false;
        check(allMajor, "Happy mood forces major scale notes");

        // Sad forces minor even when the picked scale is major.
        s.scale = kScaleMajor;
        s.mood = kMoodSad;
        const Generation gen2 = generateIdeas(s, 4242);
        bool allMinor = true;
        for (const auto& idea : gen2.ideas)
            for (const auto& n : idea.melody.notes)
                if (!pitchInScale(n.pitch, s.rootPc, kScaleMinor))
                    allMinor = false;
        check(allMinor, "Sad mood forces minor scale notes");

        // Dark lowers the melody register (max pitch <= root + 72).
        s.scale = kScaleMinor;
        s.mood = kMoodDark;
        const Generation gen3 = generateIdeas(s, 777);
        int maxPitch = 0;
        for (const auto& idea : gen3.ideas)
            for (const auto& n : idea.melody.notes)
                maxPitch = std::max(maxPitch, n.pitch);
        check(maxPitch <= 72, "Dark mood caps melody at root+72",
              "max=" + std::to_string(maxPitch));

        // Mood changes the music (same seed, different mood = different notes).
        GenerationSettings sNone = baseSettings();
        sNone.mood = kMoodNone;
        GenerationSettings sHappy = baseSettings();
        sHappy.mood = kMoodHappy;
        const Generation gNone = generateIdeas(sNone, 31337);
        const Generation gHappy = generateIdeas(sHappy, 31337);
        bool anyDiff = false;
        for (int i = 0; i < 8 && !anyDiff; ++i)
            if (gNone.ideas[i].melody.notes.size() != gHappy.ideas[i].melody.notes.size()
                || (!gNone.ideas[i].melody.notes.empty()
                    && !gHappy.ideas[i].melody.notes.empty()
                    && gNone.ideas[i].melody.notes[0].pitch
                           != gHappy.ideas[i].melody.notes[0].pitch))
                anyDiff = true;
        check(anyDiff, "mood changes the generated ideas");
    }

    // --- Scales: major/minor only (Dorian is gone) -----------------------
    {
        check(kNumScales == 2, "only 2 scales (major/minor)");
        check(scaleIntervals(kScaleMinor) == std::vector<int>({0, 2, 3, 5, 7, 8, 10}),
              "minor intervals");
        check(scaleIntervals(kScaleMajor) == std::vector<int>({0, 2, 4, 5, 7, 9, 11}),
              "major intervals");
        check(std::string(scaleName(0)) == "Minor", "scale 0 = Minor");
        check(std::string(scaleName(1)) == "Major", "scale 1 = Major");
    }

    // --- Key & Scale toggle gating (resolveSettings) ----------------------
    {
        GenerationSettings s = baseSettings();
        s.keyScaleOn = false;
        s.rootPc = 5;  // F
        s.scale = kScaleMajor;
        const GenerationSettings r1 = resolveSettings(s, 1234);
        const GenerationSettings r2 = resolveSettings(s, 1234);
        check(r1.rootPc == r2.rootPc && r1.scale == r2.scale,
              "Key&Scale OFF: same seed gives same key/scale");
        check(r1.scale == 0 || r1.scale == 1, "Key&Scale OFF: scale is major or minor");
        check(r1.rootPc >= 0 && r1.rootPc < 12, "Key&Scale OFF: root in 0..11");
        const GenerationSettings r3 = resolveSettings(s, 9876);
        check(r3.rootPc != r1.rootPc || r3.scale != r1.scale,
              "Key&Scale OFF: different seeds usually differ");

        s.keyScaleOn = true;
        const GenerationSettings r4 = resolveSettings(s, 1234);
        check(r4.rootPc == 5 && r4.scale == kScaleMajor,
              "Key&Scale ON: picked key/scale are used as-is");
    }

    // --- Piano-roll edit ops ----------------------------------------------
    {
        GenerationSettings s = baseSettings();
        Generation gen = generateIdeas(s, 555);
        Idea& idea = gen.ideas[0];
        const double loop = loopLengthBeats(s); // 16 beats
        const size_t before = idea.melody.notes.size();

        // Add: snapped to scale + 16th grid.
        Note add{61, 2.13, 0.3, 100}; // C#5-ish, off-grid
        check(addNoteToLayer(idea.melody, add, 0, kScaleMinor, loop), "add note succeeds");
        check(idea.melody.notes.size() == before + 1, "add note grows the layer");
        bool found = false;
        for (const auto& n : idea.melody.notes)
            if (n.startBeats == 2.25 && pitchInScale(n.pitch, 0, kScaleMinor))
                found = true;
        check(found, "added note snapped to scale and 16th grid");

        // Add outside the loop is rejected.
        Note outside{60, 20.0, 0.25, 90};
        check(!addNoteToLayer(idea.melody, outside, 0, kScaleMinor, loop), "add outside loop rejected");

        // Precise move/resize/delete on a hand-built layer (deterministic).
        Layer layer;
        layer.notes = {{60, 0.0, 0.5, 90}, {62, 1.0, 0.5, 90}, {64, 2.0, 0.5, 90}};
        check(moveNoteInLayer(layer, 1, 67, 3.0, 0, kScaleMinor, loop),
              "move note succeeds");
        check(layer.notes.size() == 3, "move keeps the note count");
        check(layer.notes[2].startBeats == 3.0 && layer.notes[2].pitch == 67,
              "moved note lands sorted at the end");
        check(layer.notes[0].startBeats == 0.0 && layer.notes[1].startBeats == 2.0,
              "other notes untouched by the move");
        // Move outside the loop is rejected.
        check(!moveNoteInLayer(layer, 1, 67, 20.0, 0, kScaleMinor, loop),
              "move outside loop rejected");
        check(!moveNoteInLayer(layer, 99999, 67, 3.0, 0, kScaleMinor, loop),
              "move bad index rejected");

        // Resize: min length 0.25, snapped to 16th.
        check(resizeNoteInLayer(layer, 2, 0.1, loop), "resize accepts tiny length");
        check(layer.notes[2].lengthBeats == 0.25, "resize clamps to 0.25 minimum");
        check(resizeNoteInLayer(layer, 2, 1.13, loop), "resize succeeds");
        check(std::abs(layer.notes[2].lengthBeats - 1.25) < 1e-9,
              "resize snaps to 16th grid");
        check(!resizeNoteInLayer(layer, 2, 20.0, loop),
              "resize past loop end rejected");

        // Delete.
        check(deleteNoteFromLayer(layer, 2), "delete note succeeds");
        check(layer.notes.size() == 2, "delete shrinks the layer");
        check(!deleteNoteFromLayer(layer, 99999), "delete bad index rejected");

        // snapPitchToScale: C minor scale tones stay, off-scale snaps.
        check(snapPitchToScale(60, 0, kScaleMinor) == 60, "C snaps to C");
        check(snapPitchToScale(61, 0, kScaleMinor) == 60
                  || snapPitchToScale(61, 0, kScaleMinor) == 63,
              "C# snaps to a neighbour scale tone");
        check(pitchInScale(snapPitchToScale(66, 0, kScaleMajor), 0, kScaleMajor),
              "snap result is always in scale");
        check(snapBeat(2.13) == 2.25, "snapBeat rounds to nearest 16th");
    }

    // --- X ASSIGN CC model -----------------------------------------------
    {
        const XAssign defaults = defaultXAssign();
        check(defaults.cc[0] == 74, "X slot 1 defaults to CC74 (filter cutoff)");
        check(defaults.cc[1] == 71, "X slot 2 defaults to CC71 (resonance)");
        check(defaults.cc[2] == 11, "X slot 3 defaults to CC11 (expression)");
        check(xMorphToCcValue(0.0f) == 0, "X=0 sends CC min (0)");
        check(xMorphToCcValue(0.5f) == 64, "X=0.5 sends CC 64");
        check(xMorphToCcValue(1.0f) == 127, "X=1 sends CC max (127)");
        check(xMorphToCcValue(-0.5f) == 0, "X below 0 clamps to 0");
        check(xMorphToCcValue(1.5f) == 127, "X above 1 clamps to 127");
        XAssign off;
        off.cc[0] = -1;
        off.cc[1] = -1;
        off.cc[2] = -1;
        check(off.cc[0] < 0 && off.cc[1] < 0 && off.cc[2] < 0,
              "all slots Off (-1) is representable");
    }

    // --- X ASSIGN tap-to-cycle list --------------------------------------
    {
        check(kXAssignCycleSize == 14, "cycle list has 14 entries");
        check(kXAssignCycle[0] == 74 && kXAssignCycle[1] == 71 && kXAssignCycle[2] == 11,
              "cycle starts 74, 71, 11 (filter, resonance, expression)");
        check(kXAssignCycle[kXAssignCycleSize - 1] == -1, "cycle ends with Off (-1)");
        check(nextXAssignCc(74) == 71, "tap from CC74 goes to CC71");
        check(nextXAssignCc(71) == 11, "tap from CC71 goes to CC11");
        check(nextXAssignCc(11) == 1, "tap from CC11 goes to CC1");
        check(nextXAssignCc(-1) == 74, "tap from Off wraps to CC74");
        check(nextXAssignCc(23) == -1, "tap from CC23 goes to Off");
        check(nextXAssignCc(20) == 74, "a CC not in the list cycles back to CC74",
              "CC20 is not a listed CC");
        // Walking the whole list from 74 returns to 74 after 14 taps.
        int cc = 74;
        for (int i = 0; i < kXAssignCycleSize; ++i)
            cc = nextXAssignCc(cc);
        check(cc == 74, "full cycle returns to CC74");
    }

    // --- Per-lane locks (applyLayerLocks) ---------------------------------
    {
        GenerationSettings s = baseSettings();
        const Generation previous = generateIdeas(s, 1111);
        const Generation fresh = generateIdeas(s, 2222);
        const auto& prevIdea = previous.ideas[0];
        const auto& freshIdea = fresh.ideas[0];
        bool anyDiff = false;
        for (int i = 0; i < Generation::kNumIdeas; ++i) {
            if (previous.ideas[i].chords.notes != fresh.ideas[i].chords.notes
                || previous.ideas[i].melody.notes != fresh.ideas[i].melody.notes
                || previous.ideas[i].bass.notes != fresh.ideas[i].bass.notes)
                anyDiff = true;
        }
        check(anyDiff, "two seeds give different ideas (sanity)");

        // Lock chords only: fresh chords become the previous chords,
        // melody and bass stay fresh.
        Generation locked = fresh;
        applyLayerLocks(locked, previous, {true, false, false});
        check(locked.ideas[0].chords.notes == prevIdea.chords.notes,
              "locked chords lane copied from the previous generation");
        check(locked.ideas[0].melody.notes == freshIdea.melody.notes,
              "unlocked melody lane stays fresh");
        check(locked.ideas[0].bass.notes == freshIdea.bass.notes,
              "unlocked bass lane stays fresh");

        // Locking one lane never touches the other two, for any lane.
        Generation lockedMelody = fresh;
        applyLayerLocks(lockedMelody, previous, {false, true, false});
        check(lockedMelody.ideas[0].melody.notes == prevIdea.melody.notes,
              "locked melody lane copied from the previous generation");
        check(lockedMelody.ideas[0].chords.notes == freshIdea.chords.notes,
              "chords untouched when only melody is locked");
        check(lockedMelody.ideas[0].bass.notes == freshIdea.bass.notes,
              "bass untouched when only melody is locked");

        // All locked: the whole generation is preserved.
        Generation allLocked = fresh;
        applyLayerLocks(allLocked, previous, {true, true, true});
        bool allSame = true;
        for (int i = 0; i < Generation::kNumIdeas; ++i) {
            if (allLocked.ideas[i].chords.notes != previous.ideas[i].chords.notes
                || allLocked.ideas[i].melody.notes != previous.ideas[i].melody.notes
                || allLocked.ideas[i].bass.notes != previous.ideas[i].bass.notes)
                allSame = false;
        }
        check(allSame, "all lanes locked: whole generation preserved");

        // None locked: the fresh generation is untouched.
        Generation noneLocked = fresh;
        applyLayerLocks(noneLocked, previous, {false, false, false});
        bool noneSame = true;
        for (int i = 0; i < Generation::kNumIdeas; ++i) {
            if (noneLocked.ideas[i].chords.notes != fresh.ideas[i].chords.notes
                || noneLocked.ideas[i].melody.notes != fresh.ideas[i].melody.notes
                || noneLocked.ideas[i].bass.notes != fresh.ideas[i].bass.notes)
                noneSame = false;
        }
        check(noneSame, "no lanes locked: fresh generation untouched");

        // Locks apply per idea index, not just idea 0.
        Generation lockedBass = fresh;
        applyLayerLocks(lockedBass, previous, {false, false, true});
        check(lockedBass.ideas[5].bass.notes == previous.ideas[5].bass.notes,
              "locked bass copied for idea 5 too");
        check(lockedBass.ideas[5].chords.notes == fresh.ideas[5].chords.notes,
              "idea 5 chords stay fresh when only bass is locked");
    }

    // --- Chords vary with the seed (v4 fix) ---------------------------------
    // generateChords used to ignore its rng entirely, so the chords lane
    // was identical in every idea and every SPROUT press, and the chords
    // REGEN button did nothing. Now the seed varies the inversion, the
    // rhythm, and the velocity — the progression roots stay fixed.
    {
        GenerationSettings s = baseSettings();
        // Per-lane REGEN on chords changes the chords, keeps the rest.
        auto gen = generateIdeas(s, 555);
        Idea before = gen.ideas[0];
        regenerateLayer(gen.ideas[0], 0, s);
        check(gen.ideas[0].chords.notes != before.chords.notes,
              "regenerate chords changes the chords");
        check(gen.ideas[0].melody.notes == before.melody.notes,
              "regenerate chords keeps the melody");
        check(gen.ideas[0].bass.notes == before.bass.notes,
              "regenerate chords keeps the bass");
        // A second chords REGEN gives a third version.
        Idea afterFirst = gen.ideas[0];
        regenerateLayer(gen.ideas[0], 0, s);
        check(gen.ideas[0].chords.notes != afterFirst.chords.notes,
              "regenerate chords twice gives a third version");
        // Two seeds give different chords for at least one idea.
        const auto genA = generateIdeas(s, 111);
        const auto genB = generateIdeas(s, 222);
        bool chordsDiffer = false;
        for (int i = 0; i < 8; ++i)
            if (genA.ideas[static_cast<size_t>(i)].chords.notes
                    != genB.ideas[static_cast<size_t>(i)].chords.notes)
                chordsDiffer = true;
        check(chordsDiffer, "different seeds give different chords");
        // Within one generation, not all 8 ideas share the same chords.
        bool allSame = true;
        for (int i = 1; i < 8; ++i)
            if (genA.ideas[static_cast<size_t>(i)].chords.notes
                    != genA.ideas[0].chords.notes)
                allSame = false;
        check(!allSame, "ideas in one pass have different chords");
        // The progression roots are untouched by the variation: bar 1
        // is still the tonic triad's pitch classes.
        std::set<int> pcs;
        for (const auto& n : genA.ideas[0].chords.notes)
            if (n.startBeats < 4.0)
                pcs.insert(((n.pitch % 12) + 12) % 12);
        check(pcs == std::set<int>{0, 3, 7},
              "varied chords keep the progression (trap bar 1 = i)");
    }

    // --- v4 editor layout geometry ----------------------------------------
    {
        using namespace layout;
        check(kEditorWidth == 980 && kEditorHeight == 720, "editor is 980 x 720");
        // The MIDI section is the centrepiece: larger than the pad.
        check(kPatternView.area() > kXyPad.area(),
              "MIDI section area larger than X/Y pad area",
              std::to_string(kPatternView.area()) + " vs "
                  + std::to_string(kXyPad.area()));
        check(kPatternView.w > kXyPad.w && kPatternView.h > kXyPad.h,
              "MIDI section wider AND taller than the pad");
        // The pad is compact: roughly 300 x 220 or smaller.
        check(kXyPad.w <= 320 && kXyPad.h <= 220, "X/Y pad is compact",
              std::to_string(kXyPad.w) + "x" + std::to_string(kXyPad.h));
        // Idea cards are bigger than v2's 110 x 34.
        check(kIdeaCardWidth == 110 && kIdeaCardHeight == 88,
              "idea cards are 110 x 88 (bigger than v2)");
        // v4 finger targets: nothing interactive below 36 px in its
        // smaller dimension; primary actions are 40-44 px.
        check(kMinTouchTarget == 36, "minimum finger target is 36 px");
        check(kIdeaArrowSize == 40, "idea arrows are 40 x 40");
        check(kXAssignButtonHeight == 44, "X ASSIGN cycle buttons are 44 px tall");
        check(kLayerBarControlHeight == 44, "layer bar controls are 44 px tall");
        check(kLayerBarGroupWidth == 300, "layer bar groups are 300 px wide");
        // Three 300 px groups + 10 px gaps fit the 940 px bar.
        check(10 + 3 * kLayerBarGroupWidth + 2 * 10 <= kLayerBar.w,
              "three layer groups fit inside the layer bar");
        // Everything sits inside the editor, and the main regions do
        // not overlap: pattern | pad, then cards, then layer bar.
        auto inside = [](const Rect& r) {
            return r.x >= 0 && r.y >= 0 && r.x + r.w <= kEditorWidth
                && r.y + r.h <= kEditorHeight;
        };
        check(inside(kPatternView) && inside(kXyPad) && inside(kXAssignRow)
                  && inside(kIdeaCards) && inside(kLayerBar) && inside(kBottomBar),
              "pattern, pad, X ASSIGN, cards, layer bar, bottom bar all inside the editor");
        auto overlaps = [](const Rect& a, const Rect& b) {
            return a.x < b.x + b.w && b.x < a.x + a.w
                && a.y < b.y + b.h && b.y < a.y + a.h;
        };
        check(!overlaps(kPatternView, kXyPad), "pattern view and pad do not overlap");
        check(!overlaps(kPatternView, kXAssignRow), "pattern view and X ASSIGN do not overlap");
        check(!overlaps(kXyPad, kXAssignRow), "pad and X ASSIGN do not overlap");
        check(kPatternView.y + kPatternView.h <= kIdeaCards.y,
              "pattern view ends above the idea cards");
        check(kIdeaCards.y + kIdeaCards.h <= kLayerBar.y,
              "idea cards end above the layer bar");
        check(kLayerBar.y + kLayerBar.h <= kBottomBar.y,
              "layer bar ends above the bottom bar");
        check(kXAssignRow.y >= kXyPad.y + kXyPad.h,
              "X ASSIGN row sits under the pad");
    }

    std::printf("%s: %d check(s), %d failure(s)\n",
                g_failures == 0 ? "ALL PASS" : "FAILURES", g_checks, g_failures);
    return g_failures == 0 ? 0 : 1;
}
