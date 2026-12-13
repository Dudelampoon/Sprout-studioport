// IdeaGenerator.cpp — deterministic rule-based idea generation.
// See the header for what this is and is not (no cloud AI, no training
// data — genre rules, scales, and rhythmic templates only).

#include "IdeaGenerator.h"

#include <algorithm>
#include <cmath>

namespace sprout {

namespace {

// --- Deterministic PRNG (splitmix64) --------------------------------------
struct Rng {
    std::uint64_t state;
    explicit Rng(std::uint64_t seed) : state(seed) {}
    std::uint64_t nextU64() {
        std::uint64_t z = (state += 0x9E3779B97F4A7C15ULL);
        z = (z ^ (z >> 30)) * 0xBF58476D1CE4E5B9ULL;
        z = (z ^ (z >> 27)) * 0x94D049BB133111EBULL;
        return z ^ (z >> 31);
    }
    // Uniform float in [0, 1).
    float nextFloat() {
        return static_cast<float>((nextU64() >> 11) * (1.0 / 9007199254740992.0));
    }
    // Uniform int in [0, n).
    int nextInt(int n) {
        return static_cast<int>(nextU64() % static_cast<std::uint64_t>(n));
    }
    // True with probability p.
    bool chance(float p) { return nextFloat() < p; }
};

std::uint64_t mixSeed(std::uint32_t base, std::uint32_t salt) {
    std::uint64_t z = static_cast<std::uint64_t>(base)
        + 0x9E3779B97F4A7C15ULL * (static_cast<std::uint64_t>(salt) + 1ULL);
    z = (z ^ (z >> 30)) * 0xBF58476D1CE4E5B9ULL;
    z = (z ^ (z >> 27)) * 0x94D049BB133111EBULL;
    return z ^ (z >> 31);
}

// --- Chord qualities -------------------------------------------------------
enum Quality : int {
    kAuto = 0, // diatonic third/seventh from the scale
    kMajor = 1,
    kMinor = 2,
    kDom7 = 3, // major triad + minor 7th
    kMaj7 = 4, // major triad + major 7th
    kMin7 = 5, // minor triad + minor 7th
    kAdd9 = 6, // triad + 9th
};

struct ChordSpec {
    int degree; // scale degree of the chord root, 0..6
    int quality;
};

// One chord per bar (4-bar loops). Degrees are scale degrees in the
// selected scale; qualities override the diatonic third/seventh where
// the genre wants it (e.g. V major in a minor key for boom-bap).
const ChordSpec kProgressions[kNumTags][4] = {
    // Trap: i - VI - III - VII
    {{0, kAuto}, {5, kAuto}, {2, kAuto}, {6, kAuto}},
    // Melodic Rap: i - VII - VI - VII
    {{0, kAuto}, {6, kAuto}, {5, kAuto}, {6, kAuto}},
    // 90s Rap: i - iv - VI - V(major)
    {{0, kAuto}, {3, kAuto}, {5, kAuto}, {4, kMajor}},
    // R&B: ii7 - V7 - Imaj7 - vi7
    {{1, kMin7}, {4, kDom7}, {0, kMaj7}, {5, kMin7}},
    // Alt Hip-Hop: i(add9) - VI - III - VII
    {{0, kAdd9}, {5, kAuto}, {2, kAuto}, {6, kAuto}},
    // Dark: i - bII(major) - i - VI
    {{0, kAuto}, {1, kMajor}, {0, kAuto}, {5, kAuto}},
    // Chill: Imaj7 - vi7 - IVmaj7 - V7
    {{0, kMaj7}, {5, kMin7}, {3, kMaj7}, {4, kDom7}},
};

// Rhythmic templates: 16th-slot indices within one bar (0..15).
// Each tag has three; one is picked per bar at random.
const int kMelodyTemplates[kNumTags][3][8] = {
    // Trap: syncopated, off-beat 16ths
    {{0, 3, 6, 8, 11, 14, -1, -1}, {0, 2, 5, 8, 10, 13, -1, -1}, {0, 4, 6, 11, 12, 14, -1, -1}},
    // Melodic Rap: flowing, mostly 8ths with 16th fills
    {{0, 2, 4, 6, 8, 10, 12, 14}, {0, 4, 6, 8, 12, 14, -1, -1}, {0, 2, 4, 8, 10, 12, 14, -1}},
    // 90s Rap: boom-bap pockets
    {{0, 3, 6, 8, 11, 14, -1, -1}, {0, 4, 7, 8, 12, -1, -1, -1}, {0, 2, 6, 10, 12, 14, -1, -1}},
    // R&B: smooth 8ths, long notes
    {{0, 2, 4, 6, 8, 10, 12, 14}, {0, 4, 8, 10, 12, -1, -1, -1}, {0, 2, 6, 8, 12, 14, -1, -1}},
    // Alt Hip-Hop: sparse, spacey
    {{0, 6, 8, 14, -1, -1, -1, -1}, {0, 3, 8, 11, -1, -1, -1, -1}, {0, 4, 10, 12, -1, -1, -1, -1}},
    // Dark: driving, on-beat with stabs
    {{0, 4, 6, 8, 12, 14, -1, -1}, {0, 2, 4, 8, 10, 12, -1, -1}, {0, 4, 8, 11, 14, -1, -1, -1}},
    // Chill: lazy, wide gaps
    {{0, 4, 8, 12, -1, -1, -1, -1}, {0, 6, 10, 14, -1, -1, -1, -1}, {0, 2, 8, 12, -1, -1, -1, -1}},
};

// Bass patterns per tag: (16th slot, length in beats, octave offset).
// -1 slot ends the list. Bass is the chord root unless `fifth` is set.
struct BassHit {
    int slot;
    double lengthBeats;
    int octave;
    bool fifth;
};
const BassHit kBassPatterns[kNumTags][5] = {
    // Trap: root, then 16th rolls at the end of the bar
    {{0, 1.5, 0, false}, {8, 0.5, 0, false}, {14, 0.25, 1, false}, {15, 0.25, 1, false}, {-1, 0, 0, false}},
    // Melodic Rap
    {{0, 2.0, 0, false}, {10, 0.5, 0, false}, {12, 1.0, 0, false}, {-1, 0, 0, false}, {-1, 0, 0, false}},
    // 90s Rap
    {{0, 1.0, 0, false}, {6, 0.5, 0, false}, {10, 0.5, 0, false}, {14, 0.5, 1, false}, {-1, 0, 0, false}},
    // R&B: root, fifth, root
    {{0, 1.5, 0, false}, {8, 0.5, 0, true}, {12, 1.0, 0, false}, {-1, 0, 0, false}, {-1, 0, 0, false}},
    // Alt Hip-Hop
    {{0, 2.0, 0, false}, {12, 0.5, 0, false}, {14, 0.5, 1, false}, {-1, 0, 0, false}, {-1, 0, 0, false}},
    // Dark
    {{0, 2.0, 0, false}, {8, 1.0, 0, false}, {14, 0.5, 0, false}, {-1, 0, 0, false}, {-1, 0, 0, false}},
    // Chill: long roots
    {{0, 3.5, 0, false}, {14, 0.5, 0, false}, {-1, 0, 0, false}, {-1, 0, 0, false}, {-1, 0, 0, false}},
};

// --- Mood modifiers (v2) -------------------------------------------------
// The mood is a second prompt layer on top of the genre tag. Happy
// forces major, Sad/Dark force minor; the rest shift density, register
// and note length. All of it is deterministic from the settings.
int effectiveScale(const GenerationSettings& s) {
    if (s.mood == kMoodHappy)
        return kScaleMajor;
    if (s.mood == kMoodSad || s.mood == kMoodDark)
        return kScaleMinor;
    return std::max(0, std::min(kNumScales - 1, s.scale));
}

float effectiveDensity(const GenerationSettings& s) {
    float d = s.density;
    switch (s.mood) {
        case kMoodEnergetic: d += 0.20f; break;
        case kMoodChill:     d -= 0.25f; break;
        case kMoodSad:       d -= 0.10f; break;
        case kMoodDark:      d -= 0.05f; break;
        case kMoodHappy:     d += 0.05f; break;
        default: break;
    }
    return std::max(0.05f, std::min(1.0f, d));
}

// Melody register (absolute MIDI range the random walk is clamped to).
void melodyRegister(const GenerationSettings& s, int& low, int& high) {
    low = s.rootPc + 60;
    high = s.rootPc + 84;
    if (s.mood == kMoodDark) {
        low = s.rootPc + 48;
        high = s.rootPc + 72;
    } else if (s.mood == kMoodEnergetic) {
        high = std::min(120, s.rootPc + 96);
    }
}

// Chance an on-beat melody note is a long (8th) note instead of a 16th.
float longNoteChance(const GenerationSettings& s) {
    return s.mood == kMoodChill ? 0.7f : 0.4f;
}

// Chord spec for a given bar (8-bar loops repeat the 4-bar progression
// with a return to the tonic in the last bar).
ChordSpec progressionChord(const GenerationSettings& s, int barIndex) {
    const int tag = std::max(0, std::min(kNumTags - 1, s.tag));
    const int b = barIndex % 4;
    if (s.bars == 8 && barIndex == 7)
        return kProgressions[tag][0]; // last bar returns to the tonic
    return kProgressions[tag][b];
}

// Pitch class of scale degree `degree` (0-based, may exceed 6),
// as a semitone offset from the key root, possibly above one octave.
int scaleDegreePc(const std::vector<int>& scale, int degree) {
    const int oct = degree / 7;
    const int idx = degree % 7;
    return scale[static_cast<size_t>(idx)] + 12 * oct;
}

// Apply swing: notes starting on an odd 16th slot shift later by
// swing * one 16th (0.25 beats). Clamped inside the loop.
void applySwing(std::vector<Note>& notes, float swing, double loopBeats) {
    if (swing <= 0.0f)
        return;
    for (auto& n : notes) {
        const double slotPos = n.startBeats * 4.0;
        const double nearest = std::round(slotPos);
        if (std::abs(slotPos - nearest) < 1e-6
            && static_cast<int>(nearest) % 2 == 1) {
            n.startBeats += static_cast<double>(swing) * 0.25;
            const double maxStart = loopBeats - 0.25;
            if (n.startBeats > maxStart)
                n.startBeats = maxStart;
        }
    }
}

Layer generateChords(const GenerationSettings& s, Rng& rng) {
    // The progression (roots) is fixed per tag, but the realisation
    // varies with the seed — otherwise SPROUT and per-lane REGEN could
    // never change the chords at all (v4 bug: generateChords ignored
    // its rng entirely, so the chords lane was identical in every idea
    // and every press). Per idea: an inversion (which tone is the bass
    // note), a rhythm (whole-bar pad, half notes, or quarter pulse),
    // and a small velocity variation per hit. Deterministic: same seed
    // still gives the same chords.
    const int inversion = rng.nextInt(3); // 0 root, 1 first, 2 second
    const int rhythm = rng.nextInt(3);    // 0 whole-bar, 1 halves, 2 quarters
    const int numHits = rhythm == 0 ? 1 : (rhythm == 1 ? 2 : 4);
    const double hitStep = rhythm == 0 ? 4.0 : (rhythm == 1 ? 2.0 : 1.0);
    const double hitLen = rhythm == 0 ? 3.9 : (rhythm == 1 ? 1.9 : 0.9);
    Layer layer;
    for (int bar = 0; bar < s.bars; ++bar) {
        auto pcs = chordPitchClasses(s, bar);
        if (pcs.empty())
            continue;
        // Rotate so the inversion tone is the bass note.
        const int inv = std::min(inversion, static_cast<int>(pcs.size()) - 1);
        std::rotate(pcs.begin(), pcs.begin() + inv, pcs.end());
        const int bassPc = pcs[0];
        const double start = static_cast<double>(bar) * 4.0;
        for (int h = 0; h < numHits; ++h) {
            const double hitStart = start + static_cast<double>(h) * hitStep;
            const int velocity = 74 + rng.nextInt(11);
            for (size_t i = 0; i < pcs.size(); ++i) {
                // Voicing: bass tone at octave 3 (MIDI 48 + root + pc),
                // other tones above it, kept tight (below bass + 24).
                // v7: the root was missing here — chordPitchClasses
                // returns pitch classes RELATIVE to the key root, so
                // without + rootPc every key's chords sounded in C
                // while melody and bass followed the key. (Caught by
                // the v7 key-picker tests, which finally check
                // non-C keys across all three layers.)
                const int base = 48 + s.rootPc;
                int pitch = base + pcs[i];
                if (static_cast<int>(i) > 0 && pitch < base + bassPc)
                    pitch += 12;
                while (pitch >= base + bassPc + 24)
                    pitch -= 12;
                layer.notes.push_back(Note{pitch, hitStart, hitLen, velocity});
            }
        }
    }
    return layer;
}

Layer generateMelody(const GenerationSettings& s, Rng& rng) {
    Layer layer;
    const auto scale = scaleIntervals(effectiveScale(s));
    const float density = effectiveDensity(s);
    int melLow = 60, melHigh = 84;
    melodyRegister(s, melLow, melHigh);
    const int tag = std::max(0, std::min(kNumTags - 1, s.tag));
    const double loopBeats = loopLengthBeats(s);

    // Melody lives in a two-octave ladder above middle C: steps 0..13
    // map to scale tones from root+60 up to root+83 — the melody
    // register melodyRegister() clamps to (root+60..root+84).
    // v7: the ladder used to start at root+12, four octaves below the
    // clamp, so every melody note clamped to the tonic and the melody
    // was a single repeated pitch. (Caught by the v7 key-picker
    // tests, which check the pitches actually move.)
    auto stepToPitch = [&](int step) {
        const int oct = step / 7;
        const int idx = step % 7;
        return s.rootPc + 60 + scale[static_cast<size_t>(idx)] + 12 * oct;
    };

    int step = 7; // start on the tonic, second octave
    for (int bar = 0; bar < s.bars; ++bar) {
        const auto chordPcs = chordPitchClasses(s, bar);
        const int tmpl = rng.nextInt(3);
        int notesInBar = 0;
        for (int ti = 0; ti < 8; ++ti) {
            const int slot = kMelodyTemplates[tag][tmpl][ti];
            if (slot < 0)
                break;
            // Slot 0 always sounds (the melody is never empty); other
            // slots sound with density-scaled probability.
            const float p = slot == 0 ? 1.0f : 0.35f + 0.65f * density;
            if (!rng.chance(p))
                continue;
            const double start = static_cast<double>(bar) * 4.0
                + static_cast<double>(slot) * 0.25;

            // Random walk on the scale ladder.
            const float r = rng.nextFloat();
            if (r < 0.55f)
                step += rng.chance(0.5f) ? 1 : -1;
            else if (r < 0.72f)
                step += rng.chance(0.5f) ? 2 : -2;
            else if (r < 0.82f)
                step += rng.chance(0.5f) ? 7 : -7; // octave jump
            else if (r < 0.92f)
                step += rng.chance(0.5f) ? 3 : -3;
            // else: stay on the same step (repetition).
            step = std::max(0, std::min(13, step));

            int pitch = stepToPitch(step);
            // On-beat notes lean hard toward chord tones.
            if (slot % 4 == 0 && rng.chance(0.65f) && !chordPcs.empty()) {
                const int chordPc = chordPcs[static_cast<size_t>(rng.nextInt(static_cast<int>(chordPcs.size())))];
                // Find the ladder pitch nearest the current pitch with
                // that pitch class (in the melody octave range).
                // chordPcs are already root-relative (0..11).
                int best = pitch;
                int bestDist = 100;
                for (int st = 0; st <= 13; ++st) {
                    const int cand = stepToPitch(st);
                    if (((cand - s.rootPc) % 12 + 12) % 12 == chordPc) {
                        const int dist = std::abs(cand - pitch);
                        if (dist < bestDist) {
                            bestDist = dist;
                            best = cand;
                        }
                    }
                }
                pitch = best;
            }
            // Hard clamp into the melody register (mood-aware).
            pitch = std::max(melLow, std::min(melHigh, pitch));

            const bool onBeat = slot % 4 == 0;
            const int velocity = std::max(1, std::min(127,
                78 + rng.nextInt(30) + (onBeat ? 8 : 0)));
            // Note length: 16th by default, 8th on some on-beat slots.
            const double length = (onBeat && rng.chance(longNoteChance(s))) ? 0.5 : 0.25;
            layer.notes.push_back(Note{pitch, start, length, velocity});
            ++notesInBar;
        }
        // Never leave a bar empty: force the downbeat.
        if (notesInBar == 0) {
            const int pitch = std::max(melLow,
                                       std::min(melHigh, stepToPitch(step)));
            layer.notes.push_back(Note{pitch, static_cast<double>(bar) * 4.0, 0.5, 88});
        }
    }

    applySwing(layer.notes, s.swing, loopBeats);
    return layer;
}

Layer generateBass(const GenerationSettings& s, Rng& rng) {
    Layer layer;
    const int tag = std::max(0, std::min(kNumTags - 1, s.tag));
    const double loopBeats = loopLengthBeats(s);
    const auto scale = scaleIntervals(effectiveScale(s));
    for (int bar = 0; bar < s.bars; ++bar) {
        // True chord root + fifth (v7): chordPitchClasses returns
        // SORTED pitch classes, so pcs[0] is the lowest tone, not
        // the root — the old code used it as the root and played a
        // perfect fifth above it. When the lowest tone is the
        // chord's fifth (V7 in minor) that lands off-scale and
        // off-chord, and when the chord's fifth is diminished (ii7
        // in minor) a perfect fifth is the wrong note. The bass now
        // plays the chord root (as the comment always said) and the
        // chord's own fifth (+7, or +6 when diminished).
        const ChordSpec spec = progressionChord(s, bar);
        const int chordRoot = scaleDegreePc(scale, spec.degree) % 12;
        const auto pcs = chordPitchClasses(s, bar);
        const int fifthInterval =
            std::find(pcs.begin(), pcs.end(), (chordRoot + 7) % 12) != pcs.end()
                ? 7 : 6; // diminished fifth
        for (int hi = 0; hi < 5; ++hi) {
            const BassHit hit = kBassPatterns[tag][hi];
            if (hit.slot < 0)
                break;
            // Trap rolls: the last two 16ths are density-gated.
            if (tag == kTagTrap && hit.slot >= 14 && !rng.chance(0.4f + 0.6f * effectiveDensity(s)))
                continue;
            int pitch = s.rootPc + chordRoot + 36 + 12 * hit.octave;
            if (hit.fifth)
                pitch += fifthInterval;
            // 808s stay low: fold down an octave instead of clamping
            // (v7) — clamping to 59 changes the pitch class and can
            // land off-scale; folding keeps the note.
            while (pitch > 59)
                pitch -= 12;
            while (pitch < 24)
                pitch += 12;
            const double start = static_cast<double>(bar) * 4.0
                + static_cast<double>(hit.slot) * 0.25;
            const int velocity = 100 + rng.nextInt(16);
            layer.notes.push_back(Note{pitch, start, hit.lengthBeats, velocity});
        }
    }
    applySwing(layer.notes, s.swing, loopBeats);
    return layer;
}

Idea generateIdea(const GenerationSettings& s, std::uint32_t seed) {
    Idea idea;
    idea.seed = seed;
    Rng rng(mixSeed(seed, 0x1DEA));
    idea.chords = generateChords(s, rng);
    idea.melody = generateMelody(s, rng);
    idea.bass = generateBass(s, rng);
    return idea;
}

} // namespace

} // namespace sprout

namespace sprout {

const char* tagName(int tag) {
    static const char* kNames[kNumTags] = {
        "Trap", "Melodic Rap", "90s Rap", "R&B", "Alt Hip-Hop", "Dark", "Chill",
    };
    if (tag < 0 || tag >= kNumTags)
        return "?";
    return kNames[tag];
}

const char* moodName(int mood) {
    static const char* kNames[kNumMoods] = {
        "None", "Dark", "Chill", "Energetic", "Happy", "Sad",
    };
    if (mood < 0 || mood >= kNumMoods)
        return "?";
    return kNames[mood];
}

const char* scaleName(int scale) {
    static const char* kNames[kNumScales] = {"Minor", "Major"};
    if (scale < 0 || scale >= kNumScales)
        return "?";
    return kNames[scale];
}

const char* keyName(int rootPc) {
    static const char* kNames[12] = {
        "C", "C#", "D", "D#", "E", "F", "F#", "G", "G#", "A", "A#", "B",
    };
    return kNames[((rootPc % 12) + 12) % 12];
}

std::vector<int> scaleIntervals(int scale) {
    switch (scale) {
        case kScaleMajor:  return {0, 2, 4, 5, 7, 9, 11};
        case kScaleMinor:
        default:           return {0, 2, 3, 5, 7, 8, 10};
    }
}

GenerationSettings resolveSettings(const GenerationSettings& settings,
                                   std::uint32_t baseSeed) {
    GenerationSettings resolved = settings;
    if (!settings.keyScaleOn) {
        // Key & Scale OFF: the key and scale are random per generation,
        // derived from the seed so the generation stays reproducible.
        resolved.rootPc = static_cast<int>(mixSeed(baseSeed, 0x9E77) % 12ULL);
        resolved.scale = static_cast<int>(mixSeed(baseSeed, 0x5CA1) % 2ULL);
    }
    resolved.tag = std::max(0, std::min(kNumTags - 1, resolved.tag));
    resolved.mood = std::max(0, std::min(kNumMoods - 1, resolved.mood));
    resolved.scale = std::max(0, std::min(kNumScales - 1, resolved.scale));
    resolved.rootPc = ((resolved.rootPc % 12) + 12) % 12;
    resolved.bars = resolved.bars == 8 ? 8 : 4;
    return resolved;
}

std::vector<int> chordPitchClasses(const GenerationSettings& settings, int barIndex) {
    // Chords follow the mood's effective scale (Happy = major,
    // Sad/Dark = minor), not just the picked scale.
    GenerationSettings effective = settings;
    effective.scale = effectiveScale(settings);
    const auto scale = scaleIntervals(effective.scale);
    const ChordSpec spec = progressionChord(effective, barIndex);

    // Diatonic chord tones (root / third / fifth / seventh), as pitch
    // classes relative to the key root.
    const int root = scaleDegreePc(scale, spec.degree) % 12;
    auto pc = [&](int degreeOffset) {
        const int v = scaleDegreePc(scale, spec.degree + degreeOffset);
        return ((v % 12) + 12) % 12;
    };
    int third = pc(2);
    const int fifth = pc(4);
    int seventh = pc(6);

    // Quality overrides: force the third / seventh to major or minor.
    const auto forceThird = [&](int targetOffset) {
        third = ((root + targetOffset) % 12 + 12) % 12;
    };
    const auto forceSeventh = [&](int targetOffset) {
        seventh = ((root + targetOffset) % 12 + 12) % 12;
    };

    std::vector<int> pcs = {root, third, fifth};
    switch (spec.quality) {
        case kMajor:
            forceThird(4);
            pcs = {root, third, fifth};
            break;
        case kMinor:
            forceThird(3);
            pcs = {root, third, fifth};
            break;
        case kDom7:
            forceThird(4);
            forceSeventh(10);
            pcs = {root, third, fifth, seventh};
            break;
        case kMaj7:
            forceThird(4);
            forceSeventh(11);
            pcs = {root, third, fifth, seventh};
            break;
        case kMin7:
            forceThird(3);
            forceSeventh(10);
            pcs = {root, third, fifth, seventh};
            break;
        case kAdd9: {
            const int ninth = ((root + 2) % 12 + 12) % 12;
            pcs = {root, third, fifth, ninth};
            break;
        }
        case kAuto:
        default:
            break;
    }

    std::sort(pcs.begin(), pcs.end());
    pcs.erase(std::unique(pcs.begin(), pcs.end()), pcs.end());
    return pcs;
}

Generation generateIdeas(const GenerationSettings& settings, std::uint32_t baseSeed) {
    Generation gen;
    gen.settings = settings;
    for (int i = 0; i < Generation::kNumIdeas; ++i) {
        const auto seed = static_cast<std::uint32_t>(mixSeed(baseSeed, static_cast<std::uint32_t>(i)) & 0xffffffffULL);
        gen.ideas[static_cast<size_t>(i)] = generateIdea(settings, seed);
    }
    return gen;
}

void regenerateLayer(Idea& idea, int layer, const GenerationSettings& settings) {
    // Fresh seed derived from the idea's seed + layer, so the new layer
    // differs from the old one (and from a second regeneration).
    const auto seed = static_cast<std::uint32_t>(
        mixSeed(idea.seed, static_cast<std::uint32_t>(0xA11CE + layer)) & 0xffffffffULL);
    idea.seed = seed;
    Rng rng(mixSeed(seed, 0x1DEA));
    switch (layer) {
        case 0: idea.chords = generateChords(settings, rng); break;
        case 1: idea.melody = generateMelody(settings, rng); break;
        case 2: idea.bass = generateBass(settings, rng); break;
        default: break;
    }
}

void applyLayerLocks(Generation& fresh, const Generation& previous,
                     const std::array<bool, 3>& locks) {
    for (int i = 0; i < Generation::kNumIdeas; ++i) {
        Idea& freshIdea = fresh.ideas[static_cast<size_t>(i)];
        const Idea& prevIdea = previous.ideas[static_cast<size_t>(i)];
        const Layer* prevLayers[3] = {&prevIdea.chords, &prevIdea.melody, &prevIdea.bass};
        Layer* freshLayers[3] = {&freshIdea.chords, &freshIdea.melody, &freshIdea.bass};
        for (int layer = 0; layer < 3; ++layer)
            if (locks[static_cast<size_t>(layer)])
                *freshLayers[layer] = *prevLayers[layer];
    }
}

// --- Piano-roll editing ----------------------------------------------------
int snapPitchToScale(int pitch, int rootPc, int scale) {
    pitch = std::max(0, std::min(127, pitch));
    const auto intervals = scaleIntervals(scale);
    int best = pitch;
    int bestDist = 100;
    for (int p = 0; p <= 127; ++p) {
        const int rel = ((p - rootPc) % 12 + 12) % 12;
        bool inScale = false;
        for (int iv : intervals)
            if (iv == rel) { inScale = true; break; }
        if (!inScale)
            continue;
        const int dist = std::abs(p - pitch);
        if (dist < bestDist) {
            bestDist = dist;
            best = p;
        }
    }
    return best;
}

double snapBeat(double beats) {
    return std::max(0.0, std::round(beats * 4.0) / 4.0);
}

namespace {
void sortLayer(Layer& layer) {
    std::sort(layer.notes.begin(), layer.notes.end(),
              [](const Note& a, const Note& b) { return a.startBeats < b.startBeats; });
}
} // namespace

bool addNoteToLayer(Layer& layer, const Note& note, int rootPc, int scale,
                    double loopBeats) {
    if (loopBeats <= 0.0)
        return false;
    Note n = note;
    n.pitch = snapPitchToScale(n.pitch, rootPc, scale);
    n.startBeats = snapBeat(n.startBeats);
    n.lengthBeats = std::max(0.25, snapBeat(n.lengthBeats));
    n.velocity = std::max(1, std::min(127, n.velocity));
    if (n.startBeats >= loopBeats || n.startBeats + n.lengthBeats > loopBeats + 1e-9)
        return false;
    layer.notes.push_back(n);
    sortLayer(layer);
    return true;
}

bool deleteNoteFromLayer(Layer& layer, int index) {
    if (index < 0 || index >= static_cast<int>(layer.notes.size()))
        return false;
    layer.notes.erase(layer.notes.begin() + index);
    return true;
}

bool moveNoteInLayer(Layer& layer, int index, int newPitch, double newStartBeats,
                     int rootPc, int scale, double loopBeats) {
    if (index < 0 || index >= static_cast<int>(layer.notes.size()))
        return false;
    Note& n = layer.notes[static_cast<size_t>(index)];
    const double newStart = snapBeat(newStartBeats);
    if (newStart < 0.0 || newStart >= loopBeats
        || newStart + n.lengthBeats > loopBeats + 1e-9)
        return false;
    n.pitch = snapPitchToScale(newPitch, rootPc, scale);
    n.startBeats = newStart;
    sortLayer(layer);
    return true;
}

bool resizeNoteInLayer(Layer& layer, int index, double newLengthBeats, double loopBeats) {
    if (index < 0 || index >= static_cast<int>(layer.notes.size()))
        return false;
    Note& n = layer.notes[static_cast<size_t>(index)];
    const double len = std::max(0.25, snapBeat(newLengthBeats));
    if (n.startBeats + len > loopBeats + 1e-9)
        return false;
    n.lengthBeats = len;
    return true;
}

std::string ideaName(std::uint32_t seed) {
    static const char* kFirst[] = {
        "Velvet", "Neon", "Midnight", "Golden", "Crimson", "Electric",
        "Silent", "Cosmic", "Frozen", "Burning", "Hollow", "Velvet",
        "Mango", "Psychedelic", "Lonely", "Heavy", "Sweet", "Broken",
        "Endless", "Hidden", "Wild", "Slow", "Bright", "Dark",
    };
    static const char* kSecond[] = {
        "Static", "Canyon", "Bloom", "Gas", "Dreams", "Streets",
        "Waves", "Lights", "Echo", "Fire", "Rain", "Starshine",
        "Funk", "Haze", "Drive", "Tide", "Glow", "Smoke",
        "Hours", "River", "Storm", "Gold", "Violet", "Ashes",
    };
    const int first = static_cast<int>(mixSeed(seed, 0xAA11) % 24ULL);
    const int second = static_cast<int>(mixSeed(seed, 0x5EC0) % 24ULL);
    return std::string(kFirst[first]) + " " + kSecond[second];
}

} // namespace sprout
