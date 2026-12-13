// test_generator.cpp — unit tests for Sprout's idea engine (no JUCE).
// Run: cmake -S Tests -B build-tests && cmake --build build-tests
//      && ctest --test-dir build-tests --output-on-failure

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

bool notesEqual(const std::vector<Note>& a, const std::vector<Note>& b) {
    if (a.size() != b.size())
        return false;
    for (size_t i = 0; i < a.size(); ++i) {
        if (a[i].pitch != b[i].pitch
            || std::abs(a[i].startBeats - b[i].startBeats) > 1e-9
            || std::abs(a[i].lengthBeats - b[i].lengthBeats) > 1e-9
            || a[i].velocity != b[i].velocity)
            return false;
    }
    return true;
}

bool ideasEqual(const Idea& a, const Idea& b) {
    return notesEqual(a.chords.notes, b.chords.notes)
        && notesEqual(a.melody.notes, b.melody.notes)
        && notesEqual(a.bass.notes, b.bass.notes);
}

GenerationSettings trapCminor() {
    GenerationSettings s;
    s.tag = kTagTrap;
    s.rootPc = 0; // C
    s.scale = kScaleMinor;
    s.bars = 4;
    s.density = 0.6f;
    s.swing = 0.0f;
    return s;
}

} // namespace

int main() {
    // 1. Determinism: same settings + same seed = identical generation.
    {
        const auto a = generateIdeas(trapCminor(), 12345);
        const auto b = generateIdeas(trapCminor(), 12345);
        bool same = true;
        for (int i = 0; i < 8; ++i)
            same = same && ideasEqual(a.ideas[static_cast<size_t>(i)],
                                      b.ideas[static_cast<size_t>(i)]);
        check(same, "determinism (same seed = same patterns)");
    }

    // 2. Different seeds give different ideas.
    {
        const auto a = generateIdeas(trapCminor(), 1);
        const auto b = generateIdeas(trapCminor(), 2);
        bool anyDiff = false;
        for (int i = 0; i < 8; ++i)
            anyDiff = anyDiff || !ideasEqual(a.ideas[static_cast<size_t>(i)],
                                             b.ideas[static_cast<size_t>(i)]);
        check(anyDiff, "different seeds give different ideas");
    }

    // 3. All three layers conform to the key/scale (or a chord tone of
    //    the current bar — V-major chord tones in minor are off-scale
    //    by design, and they are legal). v7: this used to check the
    //    melody only, at one key. The chords lane ignored the key
    //    root entirely (every key's chords sounded in C) and the
    //    melody ladder sat below its register clamp, so both escaped
    //    notice — the v7 key-picker tests finally exercise non-C keys
    //    across all layers, so this check does too now.
    {
        bool ok = true;
        std::string bad;
        const int roots[] = {0, 3, 6, 11};
        for (int tag = 0; tag < kNumTags; ++tag) {
            for (int scale = 0; scale < kNumScales; ++scale) {
                for (int rootPc : roots) {
                    GenerationSettings s = trapCminor();
                    s.tag = tag;
                    s.scale = scale;
                    s.rootPc = rootPc;
                    const auto gen = generateIdeas(s, 777);
                    const auto scalePcs = scaleIntervals(scale);
                    std::set<int> scaleSet(scalePcs.begin(), scalePcs.end());
                    for (const auto& idea : gen.ideas) {
                        const Layer* layers[3] = {&idea.chords, &idea.melody,
                                                  &idea.bass};
                        for (int layer = 0; layer < 3; ++layer) {
                            for (const auto& n : layers[layer]->notes) {
                                const int pc = ((n.pitch - s.rootPc) % 12 + 12) % 12;
                                if (scaleSet.count(pc) != 0)
                                    continue;
                                // Allow chord tones of the bar the note is in.
                                const int bar = static_cast<int>(n.startBeats / 4.0);
                                const auto chordPcs = chordPitchClasses(s, bar);
                                if (std::find(chordPcs.begin(), chordPcs.end(), pc)
                                        == chordPcs.end()) {
                                    ok = false;
                                    bad = "tag " + std::to_string(tag) + " scale "
                                        + std::to_string(scale) + " root "
                                        + std::to_string(rootPc) + " layer "
                                        + std::to_string(layer) + " pitch "
                                        + std::to_string(n.pitch);
                                }
                            }
                        }
                    }
                }
            }
        }
        check(ok, "all layers conform to key/scale or bar chord", bad);
    }

    // 3b. Chords follow the key: the same seed in C major and F#
    // major gives the same chord rhythm and voicing, transposed by
    // exactly +6 semitones. (Before the v7 fix the chords were
    // identical in both keys — they were always voiced in C.)
    {
        GenerationSettings sC = trapCminor();
        sC.scale = kScaleMajor;
        sC.rootPc = 0;
        GenerationSettings sF = sC;
        sF.rootPc = 6;
        const auto genC = generateIdeas(sC, 4242);
        const auto genF = generateIdeas(sF, 4242);
        bool ok = true;
        for (int i = 0; i < 8; ++i) {
            const auto& cNotes = genC.ideas[static_cast<size_t>(i)].chords.notes;
            const auto& fNotes = genF.ideas[static_cast<size_t>(i)].chords.notes;
            if (cNotes.size() != fNotes.size()) {
                ok = false;
                break;
            }
            for (size_t n = 0; n < cNotes.size(); ++n) {
                if (fNotes[n].pitch != cNotes[n].pitch + 6
                    || std::abs(fNotes[n].startBeats - cNotes[n].startBeats) > 1e-9
                    || std::abs(fNotes[n].lengthBeats - cNotes[n].lengthBeats) > 1e-9) {
                    ok = false;
                    break;
                }
            }
            if (!ok)
                break;
        }
        check(ok, "chords transpose with the key (C -> F# is +6)");
    }

    // 3c. The melody has contour: it walks the scale ladder, it is not
    // a single repeated pitch. (Before the v7 fix the ladder sat four
    // octaves below the register clamp, so every melody note clamped
    // to the tonic.)
    {
        GenerationSettings s = trapCminor();
        s.scale = kScaleMajor;
        const auto gen = generateIdeas(s, 12345);
        bool ok = true;
        for (int i = 0; i < 8; ++i) {
            std::set<int> pitches;
            for (const auto& n : gen.ideas[static_cast<size_t>(i)].melody.notes)
                pitches.insert(n.pitch);
            if (pitches.size() < 3)
                ok = false;
        }
        check(ok, "melody has contour (several distinct pitches per idea)");
    }

    // 4. Chord progressions are the genre-correct ones.
    {
        GenerationSettings s = trapCminor();
        // Trap in C minor: i (C Eb G), VI (Ab C Eb), III (Eb G Bb), VII (Bb D F)
        check(chordPitchClasses(s, 0) == std::vector<int>{0, 3, 7}, "trap bar 1 = i (C Eb G)");
        check(chordPitchClasses(s, 1) == std::vector<int>{0, 3, 8}, "trap bar 2 = VI (Ab C Eb)");
        check(chordPitchClasses(s, 2) == std::vector<int>{3, 7, 10}, "trap bar 3 = III (Eb G Bb)");
        check(chordPitchClasses(s, 3) == std::vector<int>{2, 5, 10}, "trap bar 4 = VII (Bb D F)");
        s.tag = kTagRnB;
        s.scale = kScaleMajor;
        // R&B in C major: ii7 (D F A C), V7 (G B D F), Imaj7 (C E G B), vi7 (A C E G)
        check(chordPitchClasses(s, 0) == std::vector<int>{0, 2, 5, 9}, "rnb bar 1 = ii7");
        check(chordPitchClasses(s, 1) == std::vector<int>{2, 5, 7, 11}, "rnb bar 2 = V7");
        check(chordPitchClasses(s, 2) == std::vector<int>{0, 4, 7, 11}, "rnb bar 3 = Imaj7");
        check(chordPitchClasses(s, 3) == std::vector<int>{0, 4, 7, 9}, "rnb bar 4 = vi7");
        s.tag = kTagNinetiesRap;
        s.scale = kScaleMinor;
        // 90s rap bar 4: V major (G B D) in C minor
        check(chordPitchClasses(s, 3) == std::vector<int>{2, 7, 11}, "90s rap bar 4 = V major");
    }

    // 5. Loop length is exactly bars * 4 beats.
    {
        GenerationSettings s = trapCminor();
        check(std::abs(loopLengthBeats(s) - 16.0) < 1e-9, "loop length 4 bars = 16 beats");
        s.bars = 8;
        check(std::abs(loopLengthBeats(s) - 32.0) < 1e-9, "loop length 8 bars = 32 beats");
        // 8-bar loop returns to the tonic in the last bar.
        check(chordPitchClasses(s, 7) == chordPitchClasses(s, 0),
              "8-bar loop: last bar returns to tonic chord");
    }

    // 6. Note ranges are sane: bass stays below the melody register.
    {
        bool ok = true;
        for (int tag = 0; tag < kNumTags; ++tag) {
            GenerationSettings s = trapCminor();
            s.tag = tag;
            s.rootPc = 11; // B: the highest bass pitches
            const auto gen = generateIdeas(s, 99);
            for (const auto& idea : gen.ideas) {
                int maxBass = -1, minMelody = 1000;
                for (const auto& n : idea.bass.notes)
                    maxBass = std::max(maxBass, n.pitch);
                for (const auto& n : idea.melody.notes)
                    minMelody = std::min(minMelody, n.pitch);
                if (maxBass >= minMelody || maxBass > 59 || minMelody < 60)
                    ok = false;
                for (const auto& n : idea.chords.notes)
                    if (n.pitch < 0 || n.pitch > 127)
                        ok = false;
                for (const auto& n : idea.melody.notes)
                    if (n.pitch < 0 || n.pitch > 127 || n.velocity < 1 || n.velocity > 127)
                        ok = false;
            }
        }
        check(ok, "note ranges sane (bass < 60 <= melody, all 0..127)");
    }

    // 7. Swing shifts off-16th notes and never pushes a note past the loop.
    {
        GenerationSettings s = trapCminor();
        s.swing = 0.5f;
        const auto gen = generateIdeas(s, 4242);
        bool anySwung = false;
        bool allInside = true;
        for (const auto& idea : gen.ideas) {
            for (const auto& layer : {idea.melody, idea.bass}) {
                for (const auto& n : layer.notes) {
                    const double frac = n.startBeats - std::floor(n.startBeats);
                    if (std::abs(frac - 0.125) < 1e-9 || std::abs(frac - 0.375) < 1e-9
                        || std::abs(frac - 0.625) < 1e-9 || std::abs(frac - 0.875) < 1e-9)
                        anySwung = true;
                    if (n.startBeats < 0.0 || n.startBeats >= 16.0)
                        allInside = false;
                }
            }
        }
        check(anySwung, "swing shifts off-16th notes (0.125-beat offsets present)");
        check(allInside, "swing never pushes a note past the loop end");

        s.swing = 0.0f;
        const auto gen2 = generateIdeas(s, 4242);
        bool onGrid = true;
        for (const auto& idea : gen2.ideas)
            for (const auto& n : idea.melody.notes)
                if (std::abs(n.startBeats * 4.0 - std::round(n.startBeats * 4.0)) > 1e-9)
                    onGrid = false;
        check(onGrid, "swing 0 = all melody notes on the 16th grid");
    }

    // 8. Every bar has a melody and a bassline (nothing empty).
    {
        bool ok = true;
        for (int tag = 0; tag < kNumTags; ++tag) {
            GenerationSettings s = trapCminor();
            s.tag = tag;
            s.density = 0.0f; // lowest density: still must not empty a bar
            const auto gen = generateIdeas(s, 31337);
            for (const auto& idea : gen.ideas) {
                for (int bar = 0; bar < 4; ++bar) {
                    int mel = 0, bass = 0;
                    for (const auto& n : idea.melody.notes)
                        if (static_cast<int>(n.startBeats / 4.0) == bar)
                            ++mel;
                    for (const auto& n : idea.bass.notes)
                        if (static_cast<int>(n.startBeats / 4.0) == bar)
                            ++bass;
                    if (mel == 0 || bass == 0)
                        ok = false;
                }
            }
        }
        check(ok, "every bar has melody + bass even at density 0");
    }

    // 9. Per-layer regenerate changes only that layer.
    {
        GenerationSettings s = trapCminor();
        auto gen = generateIdeas(s, 555);
        Idea before = gen.ideas[0];
        regenerateLayer(gen.ideas[0], 1, s); // melody only
        check(!notesEqual(before.melody.notes, gen.ideas[0].melody.notes),
              "regenerate melody changes the melody");
        check(notesEqual(before.chords.notes, gen.ideas[0].chords.notes),
              "regenerate melody keeps the chords");
        check(notesEqual(before.bass.notes, gen.ideas[0].bass.notes),
              "regenerate melody keeps the bass");
        Idea afterFirst = gen.ideas[0];
        regenerateLayer(gen.ideas[0], 1, s); // again: must differ again
        check(!notesEqual(afterFirst.melody.notes, gen.ideas[0].melody.notes),
              "regenerate melody twice gives a third version");
    }

    // 10. All 8 ideas exist and differ from each other.
    {
        const auto gen = generateIdeas(trapCminor(), 2026);
        bool allDiffer = true;
        for (int i = 0; i < 8 && allDiffer; ++i)
            for (int j = i + 1; j < 8; ++j)
                if (ideasEqual(gen.ideas[static_cast<size_t>(i)],
                               gen.ideas[static_cast<size_t>(j)]))
                    allDiffer = false;
        check(allDiffer, "all 8 ideas in a generation differ");
    }

    std::printf(g_failures == 0 ? "ALL PASS: 0 failure(s) (%d checks)\n"
                                : "FAILURES: %d of %d checks failed\n",
                g_failures == 0 ? g_checks : g_failures, g_checks);
    return g_failures == 0 ? 0 : 1;
}
