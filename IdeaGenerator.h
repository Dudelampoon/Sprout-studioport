// IdeaGenerator.h — Sprout's idea engine (plain C++, no JUCE dependency).
//
// What it is: a deterministic, rule-based melody / chord / bass generator
// in the *workflow* of Spawn (pick tags + key + BPM, hit SPROUT, get 8
// ideas). It is NOT Spawn's AI: there is no cloud model, no training
// data, no neural network. Ideas come from genre-correct chord
// progressions, scale-constrained melodic random walks, and rhythmic
// templates per tag — the same kind of rules a producer would use to
// sketch a loop by hand.
//
// Determinism: every idea is generated from a 32-bit seed. The same
// settings + the same seed always produce the same notes (see Tests).
// A new seed is used for every SPROUT press, so each press is fresh.
//
// v2: mood modifiers on top of the genre tag, Key & Scale OFF by
// default (a random key/scale per generation, derived from the seed),
// per-idea names, and piano-roll edit helpers (add / move / delete /
// resize notes, snapped to the scale and the 16th grid).
//
// v7: two generation bugs fixed — generateChords now voices chords
// from the key root (they used to sound in C for every key), and the
// melody ladder starts at root+60 (it used to start at root+12, four
// octaves below the register clamp, so every melody note clamped to
// the tonic). Same seed + same settings still gives the same notes;
// the notes themselves changed for non-C keys (chords) and all keys
// (melody contour).

#pragma once

#include <array>
#include <cstdint>
#include <string>
#include <vector>

namespace sprout {

// A single MIDI note inside a pattern. Times are in beats (quarter
// notes) from the start of the loop; the loop is bars * 4 beats long.
struct Note {
    int pitch = 60;          // MIDI note number, 0..127
    double startBeats = 0.0; // start, in beats from loop start
    double lengthBeats = 0.25;
    int velocity = 90;       // 1..127

    bool operator==(const Note& other) const {
        return pitch == other.pitch && startBeats == other.startBeats
            && lengthBeats == other.lengthBeats && velocity == other.velocity;
    }
    bool operator!=(const Note& other) const { return !(*this == other); }
};

struct Layer {
    std::vector<Note> notes;
};

// One idea = one chord loop + one melody + one bassline, all in the
// same key and over the same bars.
struct Idea {
    Layer chords;
    Layer melody;
    Layer bass;
    std::uint32_t seed = 0;
};

// Genre tags. Each tag carries its own chord progression and rhythmic
// templates (see IdeaGenerator.cpp).
enum Tag : int {
    kTagTrap = 0,
    kTagMelodicRap = 1,
    kTagNinetiesRap = 2,
    kTagRnB = 3,
    kTagAltHipHop = 4,
    kTagDark = 5,
    kTagChill = 6,
    kNumTags = 7,
};

// Mood tags (a second prompt layer, on top of the genre tag). None =
// no mood modifier. Happy forces major, Sad/Dark force minor, and the
// rest shift density / register / note length (see IdeaGenerator.cpp).
enum Mood : int {
    kMoodNone = 0,
    kMoodDark = 1,
    kMoodChill = 2,
    kMoodEnergetic = 3,
    kMoodHappy = 4,
    kMoodSad = 5,
    kNumMoods = 6,
};

// Scales, as semitone offsets from the root (7 notes each).
// Spawn offers major and minor only — Dorian is gone in v2.
enum Scale : int {
    kScaleMinor = 0, // natural minor: 0 2 3 5 7 8 10
    kScaleMajor = 1, // major:        0 2 4 5 7 9 11
    kNumScales = 2,
};

struct GenerationSettings {
    int tag = kTagTrap;        // 0..kNumTags-1
    int mood = kMoodNone;      // 0..kNumMoods-1
    int rootPc = 0;            // key root pitch class, 0..11 (0 = C)
    int scale = kScaleMinor;   // 0..kNumScales-1
    bool keyScaleOn = false;   // OFF by default: key/scale are random
                               // per generation (derived from the seed)
    int bars = 4;              // 4 or 8
    float density = 0.6f;      // 0..1, melody note probability
    float swing = 0.0f;        // 0..0.75, off-16th shift (fraction of a 16th)
};

struct Generation {
    static constexpr int kNumIdeas = 8;
    std::array<Idea, kNumIdeas> ideas;
    GenerationSettings settings;
};

// Tag / key / scale / mood names for the UI (order matches the enums).
const char* tagName(int tag);
const char* moodName(int mood);
const char* scaleName(int scale);
const char* keyName(int rootPc); // "C", "C#", "D", ...

// Resolve the settings a generation actually uses: when Key & Scale
// is OFF, the key and scale are derived from the base seed (so the
// generation stays reproducible from (settings, baseSeed)); when ON,
// the picked key/scale are used as-is. Mood modifiers are applied
// inside the generators, not here.
GenerationSettings resolveSettings(const GenerationSettings& settings,
                                   std::uint32_t baseSeed);

// Generate all 8 ideas for the given settings and base seed.
// Idea i uses seed = mix(baseSeed, i), so ideas differ but the whole
// generation is reproducible from (settings, baseSeed).
Generation generateIdeas(const GenerationSettings& settings, std::uint32_t baseSeed);

// Regenerate one layer of one idea in place (keeps the other layers).
// The new layer is generated from a fresh seed derived from
// (idea.seed, layer), so it differs from the old one.
void regenerateLayer(Idea& idea, int layer, const GenerationSettings& settings);
// Layer indices: 0 = chords, 1 = melody, 2 = bass.

// Lane locks (v4): copy each locked lane from `previous` into `fresh`
// (same idea index), so a locked lane's pattern survives a fresh
// generation. Unlocked lanes are left exactly as generated. Locks are
// per lane and independent: locking chords never touches melody/bass.
void applyLayerLocks(Generation& fresh, const Generation& previous,
                     const std::array<bool, 3>& locks);

// --- Piano-roll editing ----------------------------------------------------
// All edits keep notes sorted by start time. Pitches are snapped to the
// current scale (nearest scale tone); starts and lengths snap to the
// 16th grid (0.25 beats). Returns false if the edit was rejected
// (bad index, or the new note would fall outside the loop).
int snapPitchToScale(int pitch, int rootPc, int scale);
double snapBeat(double beats); // nearest 16th, clamped >= 0
bool addNoteToLayer(Layer& layer, const Note& note, int rootPc, int scale,
                    double loopBeats);
bool deleteNoteFromLayer(Layer& layer, int index);
bool moveNoteInLayer(Layer& layer, int index, int newPitch, double newStartBeats,
                     int rootPc, int scale, double loopBeats);
bool resizeNoteInLayer(Layer& layer, int index, double newLengthBeats, double loopBeats);

// Deterministic two-word name for an idea ("Velvet Static"), from its
// seed. Shown in the idea tab, like Spawn's preset names.
std::string ideaName(std::uint32_t seed);

// --- Helpers exposed for the tests (and the UI's piano-roll strips) ---
// The scale's pitch classes, as semitone offsets from the root.
std::vector<int> scaleIntervals(int scale);
// The chord (as MIDI pitch classes relative to the key root) for bar
// `barIndex` of the given settings. One chord per bar.
std::vector<int> chordPitchClasses(const GenerationSettings& settings, int barIndex);
// Loop length in beats.
inline double loopLengthBeats(const GenerationSettings& settings) {
    return static_cast<double>(settings.bars) * 4.0;
}

} // namespace sprout
