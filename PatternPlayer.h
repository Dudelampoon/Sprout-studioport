// PatternPlayer.h — sample-accurate scheduling of generated ideas.
// Plain C++, no JUCE dependency (the processor converts ScheduledEvent
// to juce::MidiMessage). Testable on Linux with a fake playhead.
//
// Behaviour:
// - Follows the host transport (ppq position in beats, isPlaying, BPM).
// - Loops the selected idea for bars * 4 beats. Idea switches requested
//   via setSelectedIdea() take effect at the next bar line: the block
//   containing the bar line is split, old idea before the line, new
//   idea after it.
// - Emits note on/off per layer (chords ch 1, melody ch 2, bass ch 3),
//   plus MIDI CCs for the X macro: one CC per X ASSIGN slot that is
//   not Off (defaults: CC74 filter cutoff, CC71 resonance, CC11
//   expression), value = morph * 127, sent only when it changes.
// - Transpose shifts all pitches (clamped 0..127): the global X/Y pad
//   transpose plus a per-layer transpose. Per-layer velocity trim
//   scales velocity (100 = as written). Solo mutes the other layers
//   (their sounding notes are killed immediately).
// - Transport stop, jumps, and new generations kill all active notes
//   (note-offs emitted at the start of the next block).

#pragma once

#include "CcAssign.h"
#include "IdeaGenerator.h"

#include <array>
#include <map>
#include <memory>
#include <utility>
#include <vector>

namespace sprout {

struct ScheduledEvent {
    int sampleOffset = 0; // samples from the start of this block
    int pitch = 60;
    int velocity = 90;
    bool noteOn = true;
    int layer = 0;        // 0 = chords, 1 = melody, 2 = bass
    int channel = 1;      // MIDI channel, 1-based
    int ccNumber = -1;    // >= 0 for a CC event (noteOn is false)
    int ccValue = 0;
};

class PatternPlayer {
public:
    void setGeneration(std::shared_ptr<const Generation> generation);
    // Request an idea switch; applies at the next bar line.
    void setSelectedIdea(int index);
    int getCurrentIdea() const { return currentIdea_; }
    void setLayerEnabled(int layer, bool enabled);
    void setLayerSolo(int layer); // -1 = no solo, 0..2 = solo that layer
    void setLayerTranspose(int layer, int semitones); // -12..+12, added to the global transpose
    void setLayerVelocityTrim(int layer, int trim); // 0..127, 100 = as written
    void setXAssign(const XAssign& assign); // X-macro CC targets (3 slots, -1 = Off)
    void setTranspose(int semitones); // -12..+12
    void setMorph(float morph);       // 0..1
    void setBpm(double bpm) { bpm_ = bpm; }

    // One block of scheduling. ppqPosition is absolute beats from the
    // transport; isPlaying false means the transport stopped.
    std::vector<ScheduledEvent> process(double ppqPosition, bool isPlaying,
                                        double sampleRate, int numSamples);

    // Position inside the current loop, in beats (for the UI playhead).
    double getLoopPositionBeats(double ppqPosition) const;
    int getCurrentBar(double ppqPosition) const;

private:
    bool layerEffectivelyEnabled(int layer) const;
    void killLayerNotes(int layer, std::vector<ScheduledEvent>& out, int sampleOffset);
    void killActiveNotes(std::vector<ScheduledEvent>& out, int sampleOffset);
    // Collect events for one beat interval [segStart, segEnd) from one idea.
    void collectSegment(const Idea& idea, double segStart, double segEnd,
                        double blockStartPpq, double blockBeats, int numSamples,
                        std::vector<ScheduledEvent>& out);
    double loopBeats() const;

    std::shared_ptr<const Generation> generation_;
    int currentIdea_ = 0;
    int pendingIdea_ = -1; // -1 = no switch requested
    bool layerEnabled_[3] = {true, true, true};
    int soloLayer_ = -1; // -1 = no solo
    int layerTranspose_[3] = {0, 0, 0};
    int layerVelocityTrim_[3] = {100, 100, 100};
    bool lastEffectiveEnabled_[3] = {true, true, true};
    XAssign xAssign_ = defaultXAssign();
    int transpose_ = 0;
    float morph_ = 0.0f;
    int lastCc_[3] = {-1, -1, -1}; // last CC value sent per X slot (-1 = never)
    double bpm_ = 140.0;

    // Active notes: (channel, pitch) -> absolute end beat.
    std::map<std::pair<int, int>, double> activeNotes_;
    // Note-offs waiting to be emitted at the start of the next block
    // (transport stop / jump / new generation).
    std::vector<ScheduledEvent> pendingOffs_;
    double lastPpq_ = -1.0; // -1 = not started
    bool wasPlaying_ = false;
};

} // namespace sprout
