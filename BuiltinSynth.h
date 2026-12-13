// BuiltinSynth.h — StudioPort variant only: tiny built-in sounds so
// Sprout is audible as an instrument. Plain C++, no JUCE, no samples,
// no files, no network. CPU-light on purpose (StudioPort emulates the
// Mac binary on the iPad): fixed 32 voices, one lookup-table oscillator
// per voice plus two harmonics, one shared one-pole low-pass.
//
// Voices are keyed by (channel, pitch) because PatternPlayer note-offs
// for notes started in earlier blocks do not always carry the original
// layer; channels 1/2/3 map to chords/melody/bass.

#pragma once

#include "PatternPlayer.h"

#include <array>
#include <vector>

namespace sprout {

class BuiltinSynth {
public:
    BuiltinSynth();

    void prepare(double sampleRate);
    void reset();
    // X/Y pad X axis, 0..1: opens the shared low-pass (the same morph
    // also goes out as the X ASSIGN MIDI CCs).
    void setMorph(float morph);

    // Render one block. `events` must be sorted by sampleOffset
    // (PatternPlayer guarantees this; incoming-MIDI notes merged by the
    // processor are re-sorted there). left/right are overwritten.
    void render(float* left, float* right, int numSamples,
                const std::vector<ScheduledEvent>& events);

    int activeVoiceCount() const;

private:
    struct Voice {
        bool active = false;
        bool releasing = false;
        int channel = 1;
        int pitch = 60;
        int layer = 0;          // 0 chords, 1 melody, 2 bass
        double phase = 0.0;     // cycles
        double phaseInc = 0.0;
        float env = 0.0f;
        float gain = 0.0f;
        float panL = 1.0f;
        float panR = 1.0f;
        int attackSamplesLeft = 0;
        float attackStep = 0.0f;
        float sustain = 0.5f;
        float decayCoeff = 0.999f;   // per-sample move toward sustain
        float releaseCoeff = 0.999f; // per-sample move toward 0
    };

    void noteOn(int channel, int pitch, int velocity);
    void noteOff(int channel, int pitch);
    float sine(double phase) const;

    static constexpr int kNumVoices = 32;
    static constexpr int kTableSize = 2048;
    std::array<Voice, kNumVoices> voices_{};
    std::array<float, kTableSize> table_{};
    double sampleRate_ = 48000.0;
    float morph_ = 0.0f;
    float lpL_ = 0.0f;
    float lpR_ = 0.0f;
};

} // namespace sprout
