// BuiltinSynth.cpp — see the header. Sounds:
//   chords (ch 1): soft pad, slow attack, sine + a little 2nd harmonic
//   melody (ch 2): pluck/keys, fast attack, decaying envelope, brighter
//   bass   (ch 3): sine sub with a touch of 2nd harmonic
// Incoming host MIDI is fed in by the processor on channel 2, so the
// StudioPort on-screen keyboard plays the melody sound.

#include "BuiltinSynth.h"

#include <algorithm>
#include <cmath>

namespace sprout {

namespace {
constexpr double kPi = 3.14159265358979323846;

// Per-sample coefficient for an exponential move with the given time
// constant (seconds).
float coeffFor(double sampleRate, double seconds) {
    if (seconds <= 0.0)
        return 0.0f;
    return static_cast<float>(std::exp(-1.0 / (sampleRate * seconds)));
}

// Cheap soft clip, keeps stacked chords from hard-clipping the host.
float softClip(float x) {
    return x / (1.0f + std::abs(x) * 0.6f);
}
} // namespace

BuiltinSynth::BuiltinSynth() {
    for (int i = 0; i < kTableSize; ++i)
        table_[static_cast<size_t>(i)] =
            static_cast<float>(std::sin(2.0 * kPi * i / kTableSize));
}

void BuiltinSynth::prepare(double sampleRate) {
    sampleRate_ = sampleRate > 0.0 ? sampleRate : 48000.0;
    reset();
}

void BuiltinSynth::reset() {
    for (auto& v : voices_)
        v = Voice{};
    lpL_ = lpR_ = 0.0f;
}

void BuiltinSynth::setMorph(float morph) {
    morph_ = std::max(0.0f, std::min(1.0f, morph));
}

int BuiltinSynth::activeVoiceCount() const {
    int n = 0;
    for (const auto& v : voices_)
        if (v.active)
            ++n;
    return n;
}

float BuiltinSynth::sine(double phase) const {
    const double wrapped = phase - std::floor(phase);
    const double pos = wrapped * kTableSize;
    const int i0 = static_cast<int>(pos) % kTableSize;
    const int i1 = (i0 + 1) % kTableSize;
    const float frac = static_cast<float>(pos - std::floor(pos));
    return table_[static_cast<size_t>(i0)] * (1.0f - frac)
         + table_[static_cast<size_t>(i1)] * frac;
}

void BuiltinSynth::noteOn(int channel, int pitch, int velocity) {
    pitch = std::max(0, std::min(127, pitch));
    velocity = std::max(1, std::min(127, velocity));
    // Same channel+pitch already sounding: retrigger that voice.
    Voice* slot = nullptr;
    for (auto& v : voices_)
        if (v.active && v.channel == channel && v.pitch == pitch)
            slot = &v;
    if (slot == nullptr)
        for (auto& v : voices_)
            if (!v.active) { slot = &v; break; }
    if (slot == nullptr) { // steal the quietest voice
        slot = &voices_[0];
        for (auto& v : voices_)
            if (v.env * v.gain < slot->env * slot->gain)
                slot = &v;
    }

    Voice& v = *slot;
    v = Voice{};
    v.active = true;
    v.channel = channel;
    v.pitch = pitch;
    v.layer = channel == 3 ? 2 : (channel == 2 ? 1 : 0);
    const double freq = 440.0 * std::pow(2.0, (pitch - 69) / 12.0);
    v.phaseInc = freq / sampleRate_;
    const float vel = static_cast<float>(velocity) / 127.0f;

    if (v.layer == 0) {          // chords: soft pad
        v.gain = 0.16f * vel;
        v.attackSamplesLeft = static_cast<int>(sampleRate_ * 0.080);
        v.sustain = 0.8f;
        v.decayCoeff = coeffFor(sampleRate_, 0.60);
        v.releaseCoeff = coeffFor(sampleRate_, 0.12);
        // Gentle spread by pitch so chords are not dead centre.
        const float pan = std::max(-0.35f, std::min(0.35f, (pitch - 60) * 0.02f));
        v.panL = 1.0f - std::max(0.0f, pan);
        v.panR = 1.0f + std::min(0.0f, pan);
    } else if (v.layer == 1) {   // melody: pluck / keys
        v.gain = 0.30f * vel;
        v.attackSamplesLeft = static_cast<int>(sampleRate_ * 0.004);
        v.sustain = 0.25f;
        v.decayCoeff = coeffFor(sampleRate_, 0.35);
        v.releaseCoeff = coeffFor(sampleRate_, 0.08);
    } else {                     // bass: sub
        v.gain = 0.38f * vel;
        v.attackSamplesLeft = static_cast<int>(sampleRate_ * 0.006);
        v.sustain = 0.85f;
        v.decayCoeff = coeffFor(sampleRate_, 0.50);
        v.releaseCoeff = coeffFor(sampleRate_, 0.06);
    }
    v.attackSamplesLeft = std::max(1, v.attackSamplesLeft);
    v.attackStep = 1.0f / static_cast<float>(v.attackSamplesLeft);
}

void BuiltinSynth::noteOff(int channel, int pitch) {
    for (auto& v : voices_)
        if (v.active && v.channel == channel && v.pitch == pitch)
            v.releasing = true;
}

void BuiltinSynth::render(float* left, float* right, int numSamples,
                          const std::vector<ScheduledEvent>& events) {
    if (numSamples <= 0)
        return;
    // Shared one-pole low-pass; X morph sweeps it from mellow to open.
    const double cutoffHz = 900.0 * std::pow(14.0, static_cast<double>(morph_));
    const float lpCoeff = static_cast<float>(
        1.0 - std::exp(-2.0 * kPi * cutoffHz / sampleRate_));

    size_t next = 0;
    for (int i = 0; i < numSamples; ++i) {
        while (next < events.size() && events[next].sampleOffset <= i) {
            const auto& e = events[next++];
            if (e.ccNumber >= 0)
                continue; // CCs go to the host; morph is set separately
            if (e.noteOn)
                noteOn(e.channel, e.pitch, e.velocity);
            else
                noteOff(e.channel, e.pitch);
        }

        float l = 0.0f, r = 0.0f;
        for (auto& v : voices_) {
            if (!v.active)
                continue;
            if (v.releasing) {
                v.env *= v.releaseCoeff;
                if (v.env < 0.0005f) { v.active = false; continue; }
            } else if (v.attackSamplesLeft > 0) {
                v.env = std::min(1.0f, v.env + v.attackStep);
                --v.attackSamplesLeft;
            } else {
                v.env = v.sustain + (v.env - v.sustain) * v.decayCoeff;
            }

            float s = sine(v.phase);
            if (v.layer == 0)
                s += 0.25f * sine(v.phase * 2.0);
            else if (v.layer == 1)
                s += 0.40f * sine(v.phase * 2.0) + 0.15f * sine(v.phase * 3.0);
            else
                s += 0.20f * sine(v.phase * 2.0);
            v.phase += v.phaseInc;
            if (v.phase >= 1.0)
                v.phase -= std::floor(v.phase);

            const float out = s * v.env * v.gain;
            l += out * v.panL;
            r += out * v.panR;
        }

        lpL_ += lpCoeff * (l - lpL_);
        lpR_ += lpCoeff * (r - lpR_);
        left[i] = softClip(lpL_);
        right[i] = softClip(lpR_);
    }
    // Events stamped past the block (should not happen) still apply,
    // so a note-off can never be lost.
    while (next < events.size()) {
        const auto& e = events[next++];
        if (e.ccNumber < 0 && !e.noteOn)
            noteOff(e.channel, e.pitch);
    }
}

} // namespace sprout
