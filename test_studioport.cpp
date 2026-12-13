// test_studioport.cpp — StudioPort VST3 variant checks.
// MIDI out is primary: channels, CCs, mute/solo, host + internal
// transport, and SOUNDS OFF = silent audio with an identical MIDI
// stream. Plus the built-in preview synth itself.

#include "BuiltinSynth.h"
#include "PluginParameters.h"
#include "SproutAudioProcessor.h"

#include <cmath>
#include <cstdio>
#include <set>
#include <string>
#include <tuple>
#include <vector>

using namespace sprout;

namespace {
int g_failures = 0, g_checks = 0;
void check(bool ok, const std::string& name) {
    ++g_checks;
    std::printf("[%s] %s\n", ok ? "PASS" : "FAIL", name.c_str());
    if (!ok) ++g_failures;
}

class FakePlayHead : public juce::AudioPlayHead {
public:
    void set(double ppq, double bpm, bool playing) {
        juce::AudioPlayHead::PositionInfo pos;
        pos.setPpqPosition(ppq);
        pos.setBpm(bpm);
        pos.setIsPlaying(playing);
        position_ = pos;
    }
    juce::Optional<juce::AudioPlayHead::PositionInfo> getPosition() const override {
        return position_;
    }
private:
    juce::Optional<juce::AudioPlayHead::PositionInfo> position_;
};

struct Run {
    double peak = 0.0;
    // (block, offset, channel, pitch, velocity, noteOn, cc, ccValue)
    std::vector<std::tuple<int,int,int,int,int,int,int,int>> midi;
    std::set<int> noteChannels;
    int noteOns = 0, ccs = 0;
};

void setBool(SproutAudioProcessor& p, const char* id, bool on) {
    if (auto* param = p.getAPVTS().getParameter(id))
        param->setValueNotifyingHost(on ? 1.0f : 0.0f);
}

// mode: 0 = host playing at 120 BPM, 1 = no playhead, 2 = host stopped
Run drive(SproutAudioProcessor& p, int mode, double beats = 16.0,
          const juce::MidiBuffer& firstBlockMidi = {}) {
    Run r;
    FakePlayHead head;
    if (mode != 1) p.setPlayHead(&head);
    p.setRateAndBufferSizeDetails(48000.0, 512);
    p.prepareToPlay(48000.0, 512);
    const double blockBeats = 512.0 / 48000.0 * 2.0; // 120 BPM
    juce::AudioBuffer<float> buffer(2, 512);
    double ppq = 0.0;
    int block = 0;
    while (ppq < beats - 1e-9) {
        head.set(ppq, 120.0, mode == 0);
        juce::MidiBuffer midi = (block == 0 ? firstBlockMidi : juce::MidiBuffer{});
        buffer.clear();
        p.processBlock(buffer, midi);
        r.peak = std::max(r.peak, static_cast<double>(buffer.getMagnitude(0, 512)));
        for (const auto meta : midi) {
            const auto m = meta.getMessage();
            const bool note = m.isNoteOn() || m.isNoteOff();
            r.midi.emplace_back(block, meta.samplePosition, m.getChannel(),
                                note ? m.getNoteNumber() : -1,
                                note ? static_cast<int>(m.getVelocity()) : -1,
                                m.isNoteOn() ? 1 : 0,
                                m.isController() ? m.getControllerNumber() : -1,
                                m.isController() ? m.getControllerValue() : 0);
            if (m.isNoteOn()) { ++r.noteOns; r.noteChannels.insert(m.getChannel()); }
            if (m.isController()) ++r.ccs;
        }
        ppq += blockBeats;
        ++block;
    }
    p.setPlayHead(nullptr);
    return r;
}

void cloneState(SproutAudioProcessor& from, SproutAudioProcessor& to) {
    juce::MemoryBlock state;
    from.getStateInformation(state);
    to.setStateInformation(state.getData(), static_cast<int>(state.getSize()));
}
} // namespace

int main() {
    juce::ScopedJuceInitialiser_GUI gui;

    // --- Hardening macros (also set explicitly in CMake) ---
#if JUCE_PLUGINHOST_AU || JUCE_PLUGINHOST_VST3 || JUCE_PLUGINHOST_VST || JUCE_PLUGINHOST_LV2
    check(false, "JUCE plugin hosting is OFF");
#else
    check(true, "JUCE plugin hosting is OFF (no AU/VST3/VST/LV2 hosting)");
#endif
#if JUCE_WEB_BROWSER || JUCE_USE_CURL
    check(false, "no web browser / curl");
#else
    check(true, "no web browser / curl");
#endif

    // --- Built-in synth alone ---
    for (int ch = 1; ch <= 3; ++ch) {
        BuiltinSynth synth; synth.prepare(48000.0);
        std::vector<float> l(48000, 0.0f), r(48000, 0.0f);
        synth.render(l.data(), r.data(), 48000,
                     {ScheduledEvent{0, ch == 3 ? 36 : 60, 100, true, ch - 1, ch, -1, 0}});
        double peak = 0.0;
        for (float x : l) peak = std::max(peak, static_cast<double>(std::abs(x)));
        check(peak > 0.01 && peak <= 1.0,
              "synth channel " + std::to_string(ch) + " audible, not clipping");
        // Release: note-off, then it must die away.
        std::vector<float> l2(48000, 0.0f), r2(48000, 0.0f);
        synth.render(l2.data(), r2.data(), 48000,
                     {ScheduledEvent{0, ch == 3 ? 36 : 60, 0, false, ch - 1, ch, -1, 0}});
        check(synth.activeVoiceCount() == 0,
              "synth channel " + std::to_string(ch) + " releases to silence");
    }
    {
        auto peakFor = [](int vel, float morph) {
            BuiltinSynth s; s.prepare(48000.0); s.setMorph(morph);
            std::vector<float> l(24000, 0.0f), r(24000, 0.0f);
            s.render(l.data(), r.data(), 24000,
                     {ScheduledEvent{0, 72, vel, true, 1, 2, -1, 0}});
            double p = 0.0; for (float x : l) p = std::max(p, (double) std::abs(x));
            return p;
        };
        check(peakFor(127, 0.5f) > peakFor(30, 0.5f) * 1.5, "velocity scales loudness");
        check(peakFor(100, 1.0f) > peakFor(100, 0.0f), "X morph opens the filter");
        BuiltinSynth s; s.prepare(48000.0);
        std::vector<float> l(512, 1.0f), r(512, 1.0f);
        s.render(l.data(), r.data(), 512, {});
        check(l[100] == 0.0f && r[100] == 0.0f, "no notes = silence (buffer overwritten)");
    }

    // --- Processor: host transport, MIDI primary ---
    SproutAudioProcessor a;
    check(a.producesMidi() && a.acceptsMidi(), "processor produces and accepts MIDI");
    check(!a.isMidiEffect(), "not a MIDI-effect type (instrument/Fx)");
    SproutAudioProcessor b; cloneState(a, b);
    const Run host = drive(a, 0);
    check(host.peak > 0.01, "host playing: built-in sounds audible");
    check(host.noteChannels == std::set<int>({1, 2, 3}),
          "MIDI out on channels 1 chords / 2 melody / 3 bass");
    check(host.noteOns > 20, "a full loop of notes emitted");
    check(host.ccs > 0, "X ASSIGN CCs emitted");

    setBool(b, Param::kSoundsOn, false);
    const Run silent = drive(b, 0);
    check(silent.peak == 0.0, "SOUNDS OFF: audio completely silent");
    check(silent.midi == host.midi, "SOUNDS OFF: MIDI stream identical");

    // --- Mute / solo respected in MIDI and audio ---
    {
        SproutAudioProcessor p; cloneState(a, p);
        setBool(p, Param::kMelodyOn, false); setBool(p, Param::kBassOn, false);
        const Run r = drive(p, 0);
        check(r.noteChannels == std::set<int>({1}), "mute melody+bass: MIDI chords only");
        check(r.peak > 0.005, "mute melody+bass: chords still audible");
    }
    {
        SproutAudioProcessor p; cloneState(a, p);
        p.setSoloLayer(1);
        const Run r = drive(p, 0);
        check(r.noteChannels == std::set<int>({2}), "solo melody: MIDI melody only");
        check(r.peak > 0.005, "solo melody: audible");
    }
    {
        SproutAudioProcessor p; cloneState(a, p);
        setBool(p, Param::kChordsOn, false); setBool(p, Param::kMelodyOn, false);
        setBool(p, Param::kBassOn, false);
        const Run r = drive(p, 0);
        check(r.noteOns == 0 && r.peak == 0.0, "all muted: no notes, silent");
    }

    // --- Transport fallbacks ---
    {
        SproutAudioProcessor p; cloneState(a, p);
        const Run r = drive(p, 1, 4.0);
        check(r.noteOns == 0 && r.peak == 0.0, "no playhead + PLAY off: stopped");
    }
    {
        SproutAudioProcessor p; cloneState(a, p);
        p.setStandalonePlaying(true);
        const Run r = drive(p, 1);
        check(r.noteOns > 20 && r.peak > 0.01,
              "no playhead + PLAY: internal clock plays MIDI and audio");
        check(r.noteChannels == std::set<int>({1, 2, 3}), "internal clock: all 3 channels");
    }
    {
        SproutAudioProcessor p; cloneState(a, p);
        p.setStandalonePlaying(true);
        const Run r = drive(p, 2);
        check(r.noteOns > 20 && r.peak > 0.01,
              "host stopped + PLAY: preview still plays (StudioPort standalone)");
    }
    {
        SproutAudioProcessor p; cloneState(a, p);
        p.setStandalonePlaying(false);
        const Run r = drive(p, 0);
        check(r.midi == host.midi, "host playing overrides preview (same stream)");
    }

    // --- Incoming keyboard MIDI plays the preview sound ---
    {
        SproutAudioProcessor p; cloneState(a, p);
        juce::MidiBuffer in;
        in.addEvent(juce::MidiMessage::noteOn(1, 64, (juce::uint8) 110), 0);
        const Run r = drive(p, 1, 2.0, in);
        check(r.peak > 0.01, "incoming MIDI note is audible while stopped");
    }

    std::printf("\n%d checks, %d failures\n", g_checks, g_failures);
    return g_failures == 0 ? 0 : 1;
}
