// test_player.cpp — unit tests for Sprout's PatternPlayer scheduler.
// Drives the player with a fake playhead (ppq advancing at 120 BPM,
// 48 kHz, 512-sample blocks) and checks the emitted MIDI events.
// Run: cmake -S Tests -B build-tests && cmake --build build-tests
//      && ctest --test-dir build-tests --output-on-failure

#include "PatternPlayer.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <map>
#include <set>
#include <string>
#include <tuple>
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

GenerationSettings trapCminor() {
    GenerationSettings s;
    s.tag = kTagTrap;
    s.rootPc = 0;
    s.scale = kScaleMinor;
    s.bars = 4;
    s.density = 0.6f;
    s.swing = 0.0f;
    return s;
}

struct CollectedEvent {
    double beat; // absolute beat of the event
    int pitch;
    int velocity;
    bool noteOn;
    int layer;
    int channel;
    int ccNumber = -1;
    int ccValue = 0;
};

// Drive the player from ppq `from` to `to` (exclusive of `to` for the
// block starts) at the given BPM, collecting all events with their
// absolute beat positions.
std::vector<CollectedEvent> drive(PatternPlayer& player, double from, double to,
                                  double bpm = 120.0, double sampleRate = 48000.0,
                                  int blockSize = 512) {
    std::vector<CollectedEvent> out;
    const double blockBeats = static_cast<double>(blockSize) / sampleRate * (bpm / 60.0);
    double ppq = from;
    while (ppq < to - 1e-9) {
        auto events = player.process(ppq, true, sampleRate, blockSize);
        for (const auto& e : events) {
            const double beat = ppq + static_cast<double>(e.sampleOffset)
                / static_cast<double>(blockSize) * blockBeats;
            out.push_back(CollectedEvent{beat, e.pitch, e.velocity, e.noteOn,
                                         e.layer, e.channel, e.ccNumber, e.ccValue});
        }
        ppq += blockBeats;
    }
    return out;
}

} // namespace

int main() {
    // 1. Full-loop note counts match the pattern; every note-on gets a
    //    note-off.
    {
        auto gen = std::make_shared<const Generation>(generateIdeas(trapCminor(), 12345));
        PatternPlayer player;
        player.setGeneration(gen);
        player.setSelectedIdea(0);
        player.setBpm(120.0);

        const auto events = drive(player, 0.0, 17.0); // one loop + flush
        std::vector<CollectedEvent> ons, offs;
        for (const auto& e : events) {
            if (e.ccNumber >= 0)
                continue;
            if (e.beat < 16.0 - 1e-6 && e.noteOn)
                ons.push_back(e);
            if (e.beat < 16.0 + 1e-6 && !e.noteOn)
                offs.push_back(e);
        }
        const Idea& idea = gen->ideas[0];
        const size_t expectedOns = idea.chords.notes.size()
            + idea.melody.notes.size() + idea.bass.notes.size();
        check(ons.size() == expectedOns,
              "MIDI output note count matches the pattern",
              "got " + std::to_string(ons.size()) + ", expected "
                  + std::to_string(expectedOns));
        check(offs.size() == ons.size(),
              "every note-on gets a note-off",
              "ons " + std::to_string(ons.size()) + ", offs " + std::to_string(offs.size()));

        // Every emitted note matches a pattern note (pitch + start beat).
        std::multiset<std::tuple<int, double, int>> expected;
        auto addLayer = [&](const Layer& layer, int layerIdx) {
            for (const auto& n : layer.notes)
                expected.emplace(n.pitch, n.startBeats, layerIdx);
        };
        addLayer(idea.chords, 0);
        addLayer(idea.melody, 1);
        addLayer(idea.bass, 2);
        bool allMatch = ons.size() == expected.size();
        for (const auto& e : ons) {
            // Find a matching expected note within one block of timing.
            bool found = false;
            for (auto it = expected.begin(); it != expected.end(); ++it) {
                if (std::get<0>(*it) == e.pitch && std::get<2>(*it) == e.layer
                    && std::abs(std::get<1>(*it) - e.beat) < 0.03) {
                    expected.erase(it);
                    found = true;
                    break;
                }
            }
            if (!found)
                allMatch = false;
        }
        check(allMatch, "emitted notes match pattern pitches + start beats");
    }

    // 2. Transpose shifts every note by exactly N semitones.
    {
        auto gen = std::make_shared<const Generation>(generateIdeas(trapCminor(), 777));
        PatternPlayer plain, transposed;
        plain.setGeneration(gen);
        transposed.setGeneration(gen);
        plain.setBpm(120.0);
        transposed.setBpm(120.0);
        transposed.setTranspose(7);
        const auto ePlain = drive(plain, 0.0, 16.0);
        const auto eTrans = drive(transposed, 0.0, 16.0);
        std::vector<int> pPlain, pTrans;
        for (const auto& e : ePlain)
            if (e.noteOn && e.ccNumber < 0)
                pPlain.push_back(e.pitch);
        for (const auto& e : eTrans)
            if (e.noteOn && e.ccNumber < 0)
                pTrans.push_back(e.pitch);
        std::sort(pPlain.begin(), pPlain.end());
        std::sort(pTrans.begin(), pTrans.end());
        bool ok = pPlain.size() == pTrans.size();
        for (size_t i = 0; i < pPlain.size() && ok; ++i)
            if (pTrans[i] - pPlain[i] != 7)
                ok = false;
        check(ok, "transpose +7 shifts all notes by exactly 7 semitones");
    }

    // 3. Idea switch takes effect at the next bar line.
    {
        auto gen = std::make_shared<const Generation>(generateIdeas(trapCminor(), 999));
        PatternPlayer player;
        player.setGeneration(gen);
        player.setSelectedIdea(0);
        player.setBpm(120.0);
        // Play bar 1, request idea 3 mid-bar, keep playing to bar 3.
        std::vector<CollectedEvent> events;
        auto run = [&](double from, double to) {
            auto ev = drive(player, from, to);
            events.insert(events.end(), ev.begin(), ev.end());
        };
        run(0.0, 1.0);
        player.setSelectedIdea(3);
        run(1.0, 8.0);

        auto noteSet = [&](const Idea& idea) {
            std::multiset<std::tuple<int, double, int>> s;
            auto add = [&](const Layer& l, int li) {
                for (const auto& n : l.notes)
                    s.emplace(n.pitch, n.startBeats, li);
            };
            add(idea.chords, 0);
            add(idea.melody, 1);
            add(idea.bass, 2);
            return s;
        };
        auto set0 = noteSet(gen->ideas[0]);
        auto set3 = noteSet(gen->ideas[3]);
        bool ok = true;
        for (const auto& e : events) {
            if (!e.noteOn || e.ccNumber >= 0)
                continue;
            auto& set = e.beat < 4.0 - 1e-6 ? set0 : set3;
            bool found = false;
            for (auto it = set.begin(); it != set.end(); ++it) {
                if (std::get<0>(*it) == e.pitch && std::get<2>(*it) == e.layer
                    && std::abs(std::get<1>(*it) - std::fmod(e.beat, 16.0)) < 0.03) {
                    set.erase(it);
                    found = true;
                    break;
                }
            }
            if (!found)
                ok = false;
        }
        check(ok, "idea switch: bars before the line play idea 0, after play idea 3");
        check(player.getCurrentIdea() == 3, "current idea is 3 after the switch");
    }

    // 4. Transport stop kills all sounding notes.
    {
        auto gen = std::make_shared<const Generation>(generateIdeas(trapCminor(), 555));
        PatternPlayer player;
        player.setGeneration(gen);
        player.setBpm(120.0);
        (void) drive(player, 0.0, 2.0); // some notes are sounding now
        auto offs = player.process(2.0, false, 48000.0, 512);
        int offCount = 0;
        for (const auto& e : offs)
            if (!e.noteOn && e.ccNumber < 0)
                ++offCount;
        check(offCount > 0, "transport stop emits note-offs for sounding notes",
              std::to_string(offCount) + " offs");
        auto nothing = player.process(2.0, false, 48000.0, 512);
        check(nothing.empty(), "stopped transport emits nothing further");
    }

    // 5. X ASSIGN: the X morph sends the three assigned CCs (defaults
    //    CC74 / CC71 / CC11), only when the value changes; Off sends nothing.
    {
        auto gen = std::make_shared<const Generation>(generateIdeas(trapCminor(), 111));
        PatternPlayer player;
        player.setGeneration(gen);
        player.setBpm(120.0);
        player.setMorph(0.5f);
        auto ev = player.process(0.0, true, 48000.0, 512);
        auto ccValue = [&](int cc) {
            for (const auto& e : ev)
                if (e.ccNumber == cc)
                    return e.ccValue;
            return -1; // not sent
        };
        check(ccValue(74) == 64, "morph 0.5 sends CC74 = 64 (default slot 1)");
        check(ccValue(71) == 64, "morph 0.5 sends CC71 = 64 (default slot 2)");
        check(ccValue(11) == 64, "morph 0.5 sends CC11 = 64 (default slot 3)");
        player.setMorph(1.0f);
        ev = player.process(0.5, true, 48000.0, 512);
        check(ccValue(74) == 127 && ccValue(71) == 127 && ccValue(11) == 127,
              "morph 1.0 sends all three CCs = 127");
        ev = player.process(1.0, true, 48000.0, 512);
        int ccCount = 0;
        for (const auto& e : ev)
            if (e.ccNumber >= 0)
                ++ccCount;
        check(ccCount == 0, "unchanged morph sends no CCs");
        // Off slot sends nothing; a custom CC is honoured.
        XAssign assign;
        assign.cc[0] = -1; // Off
        assign.cc[1] = 1;  // mod wheel
        assign.cc[2] = 11;
        player.setXAssign(assign);
        player.setMorph(0.0f);
        ev = player.process(1.5, true, 48000.0, 512);
        check(ccValue(74) == -1, "Off slot sends no CC74");
        check(ccValue(1) == 0, "custom slot sends CC1 = 0 at morph 0");
        check(ccValue(11) == 0, "slot 3 still sends CC11 = 0");
    }

    // 5b. Per-layer velocity trim scales note velocities (100 = as written).
    {
        auto gen = std::make_shared<const Generation>(generateIdeas(trapCminor(), 333));
        PatternPlayer player;
        player.setGeneration(gen);
        player.setBpm(120.0);
        player.setMorph(0.0f); // no morph thinning
        player.setLayerVelocityTrim(1, 50); // melody at half velocity
        const auto events = drive(player, 0.0, 17.0);
        const Idea& idea = gen->ideas[0];
        // Expected scaled velocity per (pitch, start) for melody.
        std::multiset<std::tuple<int, double, int>> expected;
        for (const auto& n : idea.melody.notes)
            expected.emplace(n.pitch, n.startBeats,
                             std::max(1, std::min(127, static_cast<int>(
                                 std::round(static_cast<float>(n.velocity) * 0.5f)))));
        bool ok = true;
        int matched = 0;
        for (const auto& e : events) {
            // Loop-2's beat-0 note lands at beat ~16.0 (float error):
            // same 1e-6 guard as §1.
            if (e.ccNumber >= 0 || !e.noteOn || e.layer != 1 || e.beat >= 16.0 - 1e-6)
                continue;
            bool found = false;
            for (auto it = expected.begin(); it != expected.end(); ++it) {
                if (std::get<0>(*it) == e.pitch
                    && std::abs(std::get<1>(*it) - e.beat) < 0.03
                    && std::get<2>(*it) == e.velocity) {
                    expected.erase(it);
                    found = true;
                    ++matched;
                    break;
                }
            }
            if (!found)
                ok = false;
        }
        check(ok && matched == static_cast<int>(idea.melody.notes.size()),
              "velocity trim 50 halves melody velocities",
              "matched " + std::to_string(matched) + " of "
                  + std::to_string(idea.melody.notes.size()));
    }

    // 6. Loop position / bar helpers.
    {
        PatternPlayer player;
        check(std::abs(player.getLoopPositionBeats(18.5) - 2.5) < 1e-9,
              "loop position wraps (18.5 -> 2.5 in a 16-beat loop)");
        check(player.getCurrentBar(9.0) == 2, "bar index at beat 9 is bar 3 (index 2)");
    }

    // 7. Layer off silences that layer only.
    {
        auto gen = std::make_shared<const Generation>(generateIdeas(trapCminor(), 222));
        PatternPlayer player;
        player.setGeneration(gen);
        player.setLayerEnabled(1, false); // melody off
        player.setBpm(120.0);
        const auto events = drive(player, 0.0, 16.0);
        int melOns = 0, otherOns = 0;
        for (const auto& e : events) {
            if (!e.noteOn || e.ccNumber >= 0)
                continue;
            if (e.layer == 1)
                ++melOns;
            else
                ++otherOns;
        }
        check(melOns == 0, "melody layer off = no melody notes");
        check(otherOns > 0, "other layers still play with melody off");
    }

    std::printf(g_failures == 0 ? "ALL PASS: 0 failure(s) (%d checks)\n"
                                : "FAILURES: %d of %d checks failed\n",
                g_failures == 0 ? g_checks : g_failures, g_checks);
    return g_failures == 0 ? 0 : 1;
}
