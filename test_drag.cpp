// test_drag.cpp — v5 drag-and-drop + live record-through tests.
// Needs JUCE (juce_audio_basics for MidiFile, juce_audio_utils for the
// real processor). Run via ctest; the CMake file only adds this target
// when a JUCE source tree is available (~/workspace/juce-9.0.5 on the
// build VM). Run under xvfb-run like test_editor (the processor test
// constructs the real processor; no editor is needed here).
//
// Covers:
//   (a) the temp .mid written for a drag matches the selected idea
//       exactly — Bundle has all three lanes with correct note counts,
//       pitches, and timing; a per-lane drag has only that lane; the
//       dragged file is byte-identical to the Standalone export;
//   (b) a drag started mid-playback does not change the live MIDI
//       stream the player emits (notes + CCs identical before/during/
//       after the drag write) — the record-through guarantee;
//   (c) temp-file cleanup (unique names per drag, file exists after
//       the write, gone after deleteDragMidiFile, double-delete safe).
//   (v6) Bundle drag respects mute/solo — drag what you hear: the
//       pill drags only the audible lanes (solo wins, else not-muted);
//       all muted writes no file and the status text shows the hint;
//       a per-lane drag still drags its lane even muted; the export
//       still writes the full idea; the live stream already suppresses
//       muted/soloed lanes (regression check).
//
// What this test CANNOT cover (named, not faked): the OS actually
// accepting the drop — on Linux the editor test proves the peerless
// guard cleans up instead of starting a drag, and on iOS the
// UIDragInteraction path (MidiDragIOS.mm) cannot compile on Linux at
// all. The live drop into Cubasis is only verifiable on the device.

#include "MidiDrag.h"
#include "MidiExport.h"
#include "SproutAudioProcessor.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <map>
#include <set>
#include <string>
#include <tuple>
#include <vector>

#include <juce_audio_basics/juce_audio_basics.h>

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

int countNoteOns(const juce::MidiMessageSequence& track) {
    int n = 0;
    for (int i = 0; i < track.getNumEvents(); ++i)
        if (track.getEventPointer(i)->message.isNoteOn())
            ++n;
    return n;
}

bool readMidiFile(const juce::File& file, juce::MidiFile& out) {
    juce::FileInputStream stream(file);
    if (!stream.openedOk())
        return false;
    return out.readFrom(stream);
}

// (pitch, start tick, length ticks, velocity) for every note-on in a track.
std::multiset<std::tuple<int, int, int, int>> trackNotes(const juce::MidiMessageSequence& track) {
    std::multiset<std::tuple<int, int, int, int>> out;
    for (int i = 0; i < track.getNumEvents(); ++i) {
        const auto& msg = track.getEventPointer(i)->message;
        if (!msg.isNoteOn())
            continue;
        // Find the matching note-off for the length.
        int length = 0;
        for (int j = i + 1; j < track.getNumEvents(); ++j) {
            const auto& m2 = track.getEventPointer(j)->message;
            if (m2.isNoteOff() && m2.getNoteNumber() == msg.getNoteNumber()) {
                length = static_cast<int>(track.getEventTime(j) - track.getEventTime(i));
                break;
            }
        }
        out.emplace(msg.getNoteNumber(),
                    static_cast<int>(track.getEventTime(i)),
                    length, msg.getVelocity());
    }
    return out;
}

std::multiset<std::tuple<int, int, int, int>> expectedNotes(const Layer& layer, int transpose) {
    std::multiset<std::tuple<int, int, int, int>> out;
    for (const auto& n : layer.notes)
        out.emplace(std::max(0, std::min(127, n.pitch + transpose)),
                    static_cast<int>(std::lround(n.startBeats * 480.0)),
                    static_cast<int>(std::lround(n.lengthBeats * 480.0)),
                    n.velocity);
    return out;
}

// A fake host playhead: fixed ppq / BPM / playing, advanced by the test.
class FakePlayHead : public juce::AudioPlayHead {
public:
    void set(double ppq, double bpm, bool playing) {
        juce::AudioPlayHead::PositionInfo pos;
        pos.setPpqPosition(ppq);
        pos.setBpm(bpm);
        pos.setIsPlaying(playing);
        pos.setTimeInSamples(static_cast<int64_t>(ppq / (bpm / 60.0) * 48000.0));
        position_ = pos;
    }
    juce::Optional<juce::AudioPlayHead::PositionInfo> getPosition() const override {
        return position_;
    }

private:
    juce::Optional<juce::AudioPlayHead::PositionInfo> position_;
};

struct StreamEvent {
    double beat;
    int sampleOffset;
    int pitch;
    int velocity;
    bool noteOn;
    int channel;
    int ccNumber = -1;
    int ccValue = 0;
    bool operator==(const StreamEvent& other) const {
        return std::abs(beat - other.beat) < 1e-6 && sampleOffset == other.sampleOffset
            && pitch == other.pitch && velocity == other.velocity
            && noteOn == other.noteOn && channel == other.channel
            && ccNumber == other.ccNumber && ccValue == other.ccValue;
    }
};

// Drive a processor from ppq `from` to `to` at 120 BPM, collecting the
// MIDI it emits. `onBlockBoundary` (if set) is called after each block
// with the ppq at the START of the next block — the drag hook.
std::vector<StreamEvent> driveProcessor(SproutAudioProcessor& processor, double from, double to,
                                        const std::function<void(double)>& onBlockBoundary = nullptr) {
    std::vector<StreamEvent> out;
    FakePlayHead playHead;
    processor.setPlayHead(&playHead);
    // Host simulation: JUCE's base prepareToPlay() does NOT store the
    // sample rate — the host's setPlayConfigDetails() does (via
    // setRateAndBufferSizeDetails), before prepareToPlay. A real host
    // (Cubasis, the Standalone wrapper) always does this; a bare
    // prepareToPlay() call leaves getSampleRate() == 0 and the player
    // correctly emits nothing. So the test must do the host step too.
    processor.setRateAndBufferSizeDetails(48000.0, 512);
    const double sampleRate = 48000.0;
    const int blockSize = 512;
    const double blockBeats = static_cast<double>(blockSize) / sampleRate * (120.0 / 60.0);
    juce::AudioBuffer<float> buffer(2, blockSize);
    double ppq = from;
    while (ppq < to - 1e-9) {
        playHead.set(ppq, 120.0, true);
        juce::MidiBuffer midi;
        buffer.clear();
        processor.processBlock(buffer, midi);
        for (const auto metadata : midi) {
            const auto& msg = metadata.getMessage();
            const double beat = ppq + static_cast<double>(metadata.samplePosition)
                / static_cast<double>(blockSize) * blockBeats;
            StreamEvent e;
            e.beat = beat;
            e.sampleOffset = metadata.samplePosition;
            const bool isNote = msg.isNoteOn() || msg.isNoteOff();
            e.pitch = isNote ? msg.getNoteNumber() : -1;
            e.velocity = isNote ? msg.getVelocity() : -1;
            e.noteOn = msg.isNoteOn();
            e.channel = msg.getChannel();
            e.ccNumber = msg.isController() ? msg.getControllerNumber() : -1;
            e.ccValue = msg.isController() ? msg.getControllerValue() : 0;
            out.push_back(e);
        }
        ppq += blockBeats;
        if (onBlockBoundary)
            onBlockBoundary(ppq);
    }
    processor.setPlayHead(nullptr);
    return out;
}

// (pitch, start tick, length ticks, velocity) for every note-on on
// `channel` in the whole file (any track) — the masked Bundle writer
// only adds tracks for included layers, so a channel filter is the
// right way to read a v6 drag file back.
std::multiset<std::tuple<int, int, int, int>> channelNotes(const juce::MidiFile& mf, int channel) {
    std::multiset<std::tuple<int, int, int, int>> out;
    for (int t = 0; t < mf.getNumTracks(); ++t) {
        const auto* track = mf.getTrack(t);
        for (int i = 0; i < track->getNumEvents(); ++i) {
            const auto& msg = track->getEventPointer(i)->message;
            if (!msg.isNoteOn() || msg.getChannel() != channel)
                continue;
            int length = 0;
            for (int j = i + 1; j < track->getNumEvents(); ++j) {
                const auto& m2 = track->getEventPointer(j)->message;
                if (m2.isNoteOff() && m2.getNoteNumber() == msg.getNoteNumber()) {
                    length = static_cast<int>(track->getEventTime(j) - track->getEventTime(i));
                    break;
                }
            }
            out.emplace(msg.getNoteNumber(),
                        static_cast<int>(track->getEventTime(i)),
                        length, msg.getVelocity());
        }
    }
    return out;
}

// Note-on counts per MIDI channel in the whole file.
std::map<int, int> channelNoteCounts(const juce::MidiFile& mf) {
    std::map<int, int> out;
    for (int t = 0; t < mf.getNumTracks(); ++t) {
        const auto* track = mf.getTrack(t);
        for (int i = 0; i < track->getNumEvents(); ++i) {
            const auto& msg = track->getEventPointer(i)->message;
            if (msg.isNoteOn())
                ++out[msg.getChannel()];
        }
    }
    return out;
}

// Set a processor parameter the way the UI/host would (notifies
// listeners; no editor is attached in this test, so nothing else
// observes it).
void setParam(SproutAudioProcessor& processor, const char* id, float value) {
    if (auto* p = processor.getAPVTS().getParameter(id))
        p->setValueNotifyingHost(value);
}

// Snapshot of the drag temp dir (file names, sorted) — the all-muted
// check asserts a refused drag adds nothing to it.
std::string tempListing() {
    juce::StringArray names;
    for (const auto& f : dragTempDirectory().findChildFiles(
             juce::File::findFiles, false))
        names.add(f.getFileName());
    names.sort(false);
    return names.joinIntoString("|").toStdString();
}

} // namespace

int main() {
    juce::ScopedJuceInitialiser_GUI gui;
    juce::ignoreUnused(gui);

    GenerationSettings s;
    s.tag = kTagTrap;
    s.rootPc = 0;
    s.scale = kScaleMinor;
    s.keyScaleOn = true;
    s.bars = 4;
    s.density = 0.6f;
    s.swing = 0.0f;
    const Generation gen = generateIdeas(s, 20261120);
    const Idea& idea = gen.ideas[2];
    const double bpm = 140.0;
    const int transpose = 2;

    // --- (a) Bundle drag file: exact match ---------------------------------
    std::fprintf(stderr, "SECTION Bundle drag file exactness\n"); std::fflush(stderr);
    juce::File bundleDrag;
    {
        bundleDrag = writeDragMidiFile(gen, 2, bpm, transpose, kDragBundle);
        check(bundleDrag != juce::File{}, "bundle drag write returns a file");
        check(bundleDrag.existsAsFile(), "bundle drag file exists after the write");
        check(bundleDrag.getFileName() == dragFileName(gen, 2, kDragBundle)
              || bundleDrag.getFileName().startsWith("Sprout-"),
              "bundle drag file has a human-readable Sprout name",
              bundleDrag.getFileName().toStdString());
        juce::MidiFile mf;
        check(readMidiFile(bundleDrag, mf), "bundle drag file reads back");
        check(mf.getNumTracks() == 4, "bundle drag has 4 tracks (tempo + 3 layers)",
              std::to_string(mf.getNumTracks()));
        if (mf.getNumTracks() == 4) {
            check(countNoteOns(*mf.getTrack(1)) == static_cast<int>(idea.chords.notes.size()),
                  "bundle drag chords note count matches");
            check(countNoteOns(*mf.getTrack(2)) == static_cast<int>(idea.melody.notes.size()),
                  "bundle drag melody note count matches");
            check(countNoteOns(*mf.getTrack(3)) == static_cast<int>(idea.bass.notes.size()),
                  "bundle drag bass note count matches");
            check(trackNotes(*mf.getTrack(1)) == expectedNotes(idea.chords, transpose),
                  "bundle drag chords pitches + timing + velocities match (transpose applied)");
            check(trackNotes(*mf.getTrack(2)) == expectedNotes(idea.melody, transpose),
                  "bundle drag melody pitches + timing + velocities match");
            check(trackNotes(*mf.getTrack(3)) == expectedNotes(idea.bass, transpose),
                  "bundle drag bass pitches + timing + velocities match");
        }
        // Byte-identical to the Standalone export of the same idea.
        const juce::File exportFile = dragTempDirectory().getChildFile("sprout_test_drag_export.mid");
        check(writeIdeaMidiFile(gen, 2, bpm, transpose, exportFile),
              "export of the same idea succeeds");
        check(exportFile.getSize() == bundleDrag.getSize(),
              "drag file size matches the export file size",
              std::to_string(bundleDrag.getSize()) + " vs " + std::to_string(exportFile.getSize()));
        bool bytesEqual = false;
        {
            juce::FileInputStream a(bundleDrag), b(exportFile);
            if (a.openedOk() && b.openedOk() && a.getTotalLength() == b.getTotalLength()) {
                bytesEqual = true;
                juce::MemoryBlock ba, bb;
                a.readIntoMemoryBlock(ba);
                b.readIntoMemoryBlock(bb);
                bytesEqual = (ba == bb);
            }
        }
        check(bytesEqual, "drag file is byte-identical to the export");
        exportFile.deleteFile();
    }

    // --- (a) Per-lane drag files: only that lane ---------------------------
    std::fprintf(stderr, "SECTION Per-lane drag files\n"); std::fflush(stderr);
    {
        const Layer* layers[3] = {&idea.chords, &idea.melody, &idea.bass};
        const int channels[3] = {1, 2, 3};
        const char* names[3] = {"chords", "melody", "bass"};
        for (int layer = 0; layer < 3; ++layer) {
            const juce::File f = writeDragMidiFile(gen, 2, bpm, transpose, layer);
            check(f != juce::File{}, std::string("lane drag write returns a file (") + names[layer] + ")");
            check(f.getFileName().contains(names[layer]),
                  std::string("lane drag file name names the lane (") + names[layer] + ")",
                  f.getFileName().toStdString());
            juce::MidiFile mf;
            check(readMidiFile(f, mf), std::string("lane drag file reads back (") + names[layer] + ")");
            check(mf.getNumTracks() == 2,
                  std::string("lane drag has 2 tracks (tempo + layer) (") + names[layer] + ")",
                  std::to_string(mf.getNumTracks()));
            if (mf.getNumTracks() == 2) {
                check(countNoteOns(*mf.getTrack(1)) == static_cast<int>(layers[layer]->notes.size()),
                      std::string("lane drag note count matches the lane (") + names[layer] + ")");
                check(trackNotes(*mf.getTrack(1)) == expectedNotes(*layers[layer], transpose),
                      std::string("lane drag pitches + timing match (") + names[layer] + ")");
                // The lane keeps its Bundle channel.
                bool channelOk = true;
                for (int i = 0; i < mf.getTrack(1)->getNumEvents(); ++i) {
                    const auto& msg = mf.getTrack(1)->getEventPointer(i)->message;
                    if (msg.isNoteOn() && msg.getChannel() != channels[layer])
                        channelOk = false;
                }
                check(channelOk, std::string("lane drag keeps its Bundle channel (")
                      + names[layer] + " ch " + std::to_string(channels[layer]) + ")");
            }
            deleteDragMidiFile(f);
            check(!f.existsAsFile(), std::string("lane drag file gone after delete (") + names[layer] + ")");
        }
    }

    // --- Bad inputs rejected --------------------------------------------------
    std::fprintf(stderr, "SECTION Bad inputs\n"); std::fflush(stderr);
    {
        check(writeDragMidiFile(gen, 99, bpm, 0, kDragBundle) == juce::File{},
              "drag rejects bad idea index");
        check(writeDragMidiFile(gen, 2, bpm, 0, 5) == juce::File{},
              "drag rejects bad layer 5");
        check(writeDragMidiFile(gen, 2, bpm, 0, -3) == juce::File{},
              "drag rejects bad layer -3");
        check(dragFileName(gen, 99, kDragBundle) == "Sprout.mid",
              "drag file name with a bad idea index is just Sprout.mid",
              dragFileName(gen, 99, kDragBundle).toStdString());
    }

    // --- (c) Unique names + cleanup -------------------------------------------
    std::fprintf(stderr, "SECTION Unique names + cleanup\n"); std::fflush(stderr);
    {
        const juce::File first = writeDragMidiFile(gen, 2, bpm, transpose, kDragBundle);
        const juce::File second = writeDragMidiFile(gen, 2, bpm, transpose, kDragBundle);
        check(first != juce::File{} && second != juce::File{},
              "two consecutive drag writes both succeed");
        check(first.getFullPathName() != second.getFullPathName(),
              "two drags get different file names",
              first.getFileName().toStdString() + " vs " + second.getFileName().toStdString());
        check(first.existsAsFile() && second.existsAsFile(),
              "both drag files exist at once");
        deleteDragMidiFile(first);
        check(!first.existsAsFile(), "first drag file gone after delete");
        check(second.existsAsFile(), "deleting the first drag leaves the second alone");
        deleteDragMidiFile(first); // double-delete is safe
        check(!first.existsAsFile(), "double-delete is safe");
        deleteDragMidiFile(juce::File{}); // empty file is safe
        check(true, "delete of an empty File is safe");
        deleteDragMidiFile(second);
        check(!second.existsAsFile(), "second drag file gone after delete");
        deleteDragMidiFile(bundleDrag);
        check(!bundleDrag.existsAsFile(), "bundle drag file gone after delete");
    }

    // --- Processor prepareDragMidiFile -----------------------------------------
    std::fprintf(stderr, "SECTION Processor prepareDragMidiFile\n"); std::fflush(stderr);
    {
        SproutAudioProcessor processor;
        processor.prepareToPlay(48000.0, 512);
        const juce::File f = processor.prepareDragMidiFile(kDragBundle);
        check(f != juce::File{}, "processor prepareDragMidiFile returns a file");
        check(f.existsAsFile(), "processor drag file exists");
        juce::MidiFile mf;
        if (readMidiFile(f, mf)) {
            const int current = processor.getCurrentIdea();
            const Idea& currentIdea = processor.getGeneration()->ideas[static_cast<size_t>(current)];
            check(mf.getNumTracks() == 4, "processor drag file has 4 tracks");
            if (mf.getNumTracks() == 4)
                check(countNoteOns(*mf.getTrack(2)) == static_cast<int>(currentIdea.melody.notes.size()),
                      "processor drag melody count matches the current idea");
        } else {
            check(false, "processor drag file reads back");
        }
        const juce::File lane = processor.prepareDragMidiFile(2);
        check(lane != juce::File{} && lane.existsAsFile(),
              "processor prepareDragMidiFile works per-lane (bass)");
        deleteDragMidiFile(f);
        deleteDragMidiFile(lane);
    }

    // --- (b) Live stream untouched by a drag mid-playback -----------------------
    std::fprintf(stderr, "SECTION Live stream untouched by a drag mid-playback\n"); std::fflush(stderr);
    {
        SproutAudioProcessor procA, procB;
        procA.prepareToPlay(48000.0, 512);
        procB.prepareToPlay(48000.0, 512);
        // Sync procB to procA exactly (same seed, notes, parameters)
        // through the state round-trip, so the two streams must match.
        juce::MemoryBlock state;
        procA.getStateInformation(state);
        procB.setStateInformation(state.getData(), static_cast<int>(state.getSize()));
        check(procA.getGeneration() != nullptr && procB.getGeneration() != nullptr,
              "both processors have generations");
        if (procA.getGeneration() && procB.getGeneration()) {
            const auto& a = procA.getGeneration()->ideas[0];
            const auto& b = procB.getGeneration()->ideas[0];
            check(a.chords.notes == b.chords.notes && a.melody.notes == b.melody.notes
                      && a.bass.notes == b.bass.notes,
                  "state round-trip syncs the generations");
        }

        // procA: a drag starts at the loop-2 boundary (ppq 16.0) — the
        // temp file is written and deleted between blocks, exactly as
        // the editor's drag lifecycle does. procB: no drag at all.
        juce::File dragFileDuringPlayback;
        bool dragFileExistedMidPlayback = false;
        bool dragTriggered = false;
        auto streamA = driveProcessor(procA, 0.0, 32.0, [&](double nextPpq) {
            if (!dragTriggered && nextPpq >= 16.0 - 1e-9) {
                dragTriggered = true;
                dragFileDuringPlayback = procA.prepareDragMidiFile(kDragBundle);
                dragFileExistedMidPlayback = dragFileDuringPlayback.existsAsFile();
                deleteDragMidiFile(dragFileDuringPlayback);
            }
        });
        auto streamB = driveProcessor(procB, 0.0, 32.0);
        check(dragTriggered, "the mid-playback drag hook fired");
        check(dragFileDuringPlayback != juce::File{},
              "drag file was written mid-playback");
        check(dragFileExistedMidPlayback, "drag file existed mid-playback");
        check(!dragFileDuringPlayback.existsAsFile(),
              "drag file gone after the mid-playback delete");
        check(!streamA.empty(), "processor A emitted a live stream",
              std::to_string(streamA.size()) + " events");
        check(streamA.size() == streamB.size(),
              "live stream event count identical with and without the drag",
              std::to_string(streamA.size()) + " vs " + std::to_string(streamB.size()));
        bool streamsEqual = streamA.size() == streamB.size();
        size_t firstDiff = 0;
        for (size_t i = 0; i < streamA.size() && i < streamB.size(); ++i) {
            if (!(streamA[i] == streamB[i])) {
                streamsEqual = false;
                firstDiff = i;
                break;
            }
        }
        check(streamsEqual,
              "live stream (notes + CCs + timing) identical with a drag mid-playback",
              streamsEqual ? "" : "first difference at event " + std::to_string(firstDiff));
        // The stream actually contains notes and CCs on both sides of
        // the drag boundary, so the check is not vacuous.
        int onsBefore = 0, onsAfter = 0, ccsTotal = 0;
        for (const auto& e : streamA) {
            if (e.noteOn && e.ccNumber < 0 && e.beat < 16.0)
                ++onsBefore;
            if (e.noteOn && e.ccNumber < 0 && e.beat >= 16.0)
                ++onsAfter;
            if (e.ccNumber >= 0)
                ++ccsTotal;
        }
        check(onsBefore > 0 && onsAfter > 0,
              "stream has note-ons before AND after the drag boundary",
              std::to_string(onsBefore) + " before, " + std::to_string(onsAfter) + " after");
        check(ccsTotal > 0,
              "stream carries X ASSIGN CCs (covered by the equality check)",
              std::to_string(ccsTotal) + " CC events");
    }

    // --- (v6) Bundle drag respects mute/solo — drag what you hear ------
    std::fprintf(stderr, "SECTION Bundle drag respects mute/solo (v6)\n"); std::fflush(stderr);
    {
        SproutAudioProcessor processor;
        processor.prepareToPlay(48000.0, 512);
        check(processor.getGeneration() != nullptr, "v6 processor has a generation");
        const int current = processor.getCurrentIdea();
        const Idea& currentIdea = processor.getGeneration()->ideas[static_cast<size_t>(current)];
        const auto& chords = currentIdea.chords;
        const auto& melody = currentIdea.melody;
        const auto& bass = currentIdea.bass;
        check(!chords.notes.empty() && !melody.notes.empty() && !bass.notes.empty(),
              "v6 current idea has notes on all three lanes");

        // (a) Mute melody + bass: the pill drags chords only.
        setParam(processor, Param::kMelodyOn, 0.0f);
        setParam(processor, Param::kBassOn, 0.0f);
        {
            const juce::File f = processor.prepareDragMidiFile(kDragBundle);
            check(f != juce::File{}, "muted melody+bass: bundle drag still writes a file");
            check(f.existsAsFile(), "muted melody+bass: bundle drag file exists");
            check(!f.getFileName().contains("chords")
                      && !f.getFileName().contains("melody")
                      && !f.getFileName().contains("bass"),
                  "muted melody+bass: bundle drag file keeps the plain Bundle name",
                  f.getFileName().toStdString());
            juce::MidiFile mf;
            if (readMidiFile(f, mf)) {
                const auto counts = channelNoteCounts(mf);
                check(counts.size() == 1 && counts.count(1) == 1,
                      "muted melody+bass: drag file has notes on channel 1 only");
                check(counts.count(1) != 0
                          && counts.at(1) == static_cast<int>(chords.notes.size()),
                      "muted melody+bass: drag file chords count matches");
                check(channelNotes(mf, 1) == expectedNotes(chords, 0),
                      "muted melody+bass: drag file chords pitches + timing match");
            } else {
                check(false, "muted melody+bass: drag file reads back");
            }
            deleteDragMidiFile(f);
        }

        // (b) Solo melody: the pill drags melody only.
        setParam(processor, Param::kMelodyOn, 1.0f);
        setParam(processor, Param::kBassOn, 1.0f);
        processor.setSoloLayer(1);
        {
            const juce::File f = processor.prepareDragMidiFile(kDragBundle);
            check(f != juce::File{}, "solo melody: bundle drag writes a file");
            juce::MidiFile mf;
            if (readMidiFile(f, mf)) {
                const auto counts = channelNoteCounts(mf);
                check(counts.size() == 1 && counts.count(2) == 1,
                      "solo melody: drag file has notes on channel 2 only");
                check(counts.at(2) == static_cast<int>(melody.notes.size()),
                      "solo melody: drag file melody count matches");
                check(channelNotes(mf, 2) == expectedNotes(melody, 0),
                      "solo melody: drag file melody pitches + timing match");
            } else {
                check(false, "solo melody: drag file reads back");
            }
            deleteDragMidiFile(f);
        }
        processor.setSoloLayer(-1);

        // (c) Mute chords only: the pill drags melody + bass.
        setParam(processor, Param::kChordsOn, 0.0f);
        {
            const juce::File f = processor.prepareDragMidiFile(kDragBundle);
            check(f != juce::File{}, "muted chords: bundle drag writes a file");
            juce::MidiFile mf;
            if (readMidiFile(f, mf)) {
                const auto counts = channelNoteCounts(mf);
                check(counts.size() == 2 && counts.count(2) == 1 && counts.count(3) == 1,
                      "muted chords: drag file has notes on channels 2 and 3 only");
                check(counts.at(2) == static_cast<int>(melody.notes.size())
                          && counts.at(3) == static_cast<int>(bass.notes.size()),
                      "muted chords: drag file melody + bass counts match");
            } else {
                check(false, "muted chords: drag file reads back");
            }
            deleteDragMidiFile(f);
        }
        setParam(processor, Param::kChordsOn, 1.0f);

        // (d) All muted: no file, no drag, and the status hint shows.
        setParam(processor, Param::kChordsOn, 0.0f);
        setParam(processor, Param::kMelodyOn, 0.0f);
        setParam(processor, Param::kBassOn, 0.0f);
        {
            const auto before = tempListing();
            const juce::File f = processor.prepareDragMidiFile(kDragBundle);
            check(f == juce::File{}, "all muted: bundle drag returns no file");
            check(tempListing() == before,
                  "all muted: bundle drag writes no temp file");
            check(processor.getStatusText().contains("muted"),
                  "all muted: status text shows the hint",
                  processor.getStatusText().toStdString());
            // Unmute one lane: the hint clears without any drag.
            setParam(processor, Param::kChordsOn, 1.0f);
            check(!processor.getStatusText().contains("muted"),
                  "status text back to normal after unmuting a lane",
                  processor.getStatusText().toStdString());
            // And the hint is one-shot: muting everything again does
            // NOT bring it back without a new refused drag.
            setParam(processor, Param::kChordsOn, 0.0f);
            check(!processor.getStatusText().contains("muted"),
                  "hint does not reappear on re-muting without a drag");
            // A successful drag also clears the hint: refuse, then
            // solo a lane and drag successfully.
            {
                const juce::File refused = processor.prepareDragMidiFile(kDragBundle);
                check(refused == juce::File{}, "all muted: second refusal also returns no file");
                check(processor.getStatusText().contains("muted"),
                      "hint shows again after a second refused drag");
            }
            processor.setSoloLayer(1);
            const juce::File ok = processor.prepareDragMidiFile(kDragBundle);
            check(ok != juce::File{}, "solo after refusal: bundle drag succeeds");
            check(!processor.getStatusText().contains("muted"),
                  "successful drag clears the hint",
                  processor.getStatusText().toStdString());
            deleteDragMidiFile(ok);
            processor.setSoloLayer(-1);
        }
        setParam(processor, Param::kChordsOn, 1.0f);
        setParam(processor, Param::kMelodyOn, 1.0f);
        setParam(processor, Param::kBassOn, 1.0f);

        // (e) Per-lane drag ignores mute/solo: a muted lane still drags.
        setParam(processor, Param::kMelodyOn, 0.0f);
        {
            const juce::File f = processor.prepareDragMidiFile(1);
            check(f != juce::File{}, "muted melody: per-lane drag still writes a file");
            juce::MidiFile mf;
            if (readMidiFile(f, mf)) {
                const auto counts = channelNoteCounts(mf);
                check(counts.size() == 1 && counts.count(2) == 1
                          && counts.at(2) == static_cast<int>(melody.notes.size()),
                      "muted melody: per-lane drag has all the melody notes");
            } else {
                check(false, "muted melody: per-lane drag file reads back");
            }
            deleteDragMidiFile(f);
        }
        // Even soloed-out: solo bass, drag the (muted) melody lane.
        processor.setSoloLayer(2);
        {
            const juce::File f = processor.prepareDragMidiFile(1);
            check(f != juce::File{}, "solo bass + muted melody: per-lane drag still writes");
            juce::MidiFile mf;
            if (readMidiFile(f, mf)) {
                const auto counts = channelNoteCounts(mf);
                check(counts.size() == 1 && counts.count(2) == 1
                          && counts.at(2) == static_cast<int>(melody.notes.size()),
                      "solo bass + muted melody: per-lane drag still has the melody");
            } else {
                check(false, "solo bass + muted melody: per-lane drag file reads back");
            }
            deleteDragMidiFile(f);
        }
        processor.setSoloLayer(-1);
        setParam(processor, Param::kMelodyOn, 1.0f);

        // Export is UNCHANGED by mute/solo: the full idea, all lanes.
        setParam(processor, Param::kMelodyOn, 0.0f);
        setParam(processor, Param::kBassOn, 0.0f);
        {
            const juce::File exportFile =
                dragTempDirectory().getChildFile("sprout_test_v6_export.mid");
            check(processor.exportCurrentIdeaMidi(exportFile),
                  "export with muted lanes still succeeds");
            juce::MidiFile mf;
            if (readMidiFile(exportFile, mf)) {
                check(mf.getNumTracks() == 4,
                      "export with muted lanes still has 4 tracks (tempo + 3)",
                      std::to_string(mf.getNumTracks()));
                if (mf.getNumTracks() == 4) {
                    check(countNoteOns(*mf.getTrack(1)) == static_cast<int>(chords.notes.size()),
                          "export with muted lanes still has the chords");
                    check(countNoteOns(*mf.getTrack(2)) == static_cast<int>(melody.notes.size()),
                          "export with muted lanes still has the melody");
                    check(countNoteOns(*mf.getTrack(3)) == static_cast<int>(bass.notes.size()),
                          "export with muted lanes still has the bass");
                }
            } else {
                check(false, "export with muted lanes reads back");
            }
            exportFile.deleteFile();
        }
        setParam(processor, Param::kMelodyOn, 1.0f);
        setParam(processor, Param::kBassOn, 1.0f);

        // (f) Live record-through already suppresses muted/soloed lanes
        // (regression check — the player, not the drag, does this).
        {
            SproutAudioProcessor proc;
            proc.prepareToPlay(48000.0, 512);
            setParam(proc, Param::kMelodyOn, 0.0f);
            setParam(proc, Param::kBassOn, 0.0f);
            const auto stream = driveProcessor(proc, 0.0, 32.0);
            int onsCh1 = 0, onsCh2 = 0, onsCh3 = 0, offsCh2 = 0, offsCh3 = 0;
            for (const auto& e : stream) {
                if (e.ccNumber >= 0)
                    continue;
                if (e.channel == 1 && e.noteOn)
                    ++onsCh1;
                if (e.channel == 2 && e.noteOn)
                    ++onsCh2;
                if (e.channel == 3 && e.noteOn)
                    ++onsCh3;
                if (e.channel == 2 && !e.noteOn)
                    ++offsCh2;
                if (e.channel == 3 && !e.noteOn)
                    ++offsCh3;
            }
            check(onsCh1 > 0, "live stream with muted lanes still plays chords",
                  std::to_string(onsCh1) + " chord note-ons");
            check(onsCh2 == 0 && onsCh3 == 0,
                  "live stream emits no muted-lane note-ons",
                  std::to_string(onsCh2) + " melody, " + std::to_string(onsCh3) + " bass");
            check(offsCh2 == 0 && offsCh3 == 0,
                  "live stream emits no muted-lane note-offs either");
            // Solo melody: only channel 2 sounds.
            setParam(proc, Param::kMelodyOn, 1.0f);
            setParam(proc, Param::kBassOn, 1.0f);
            proc.setSoloLayer(1);
            const auto soloStream = driveProcessor(proc, 0.0, 32.0);
            int sOnsCh1 = 0, sOnsCh2 = 0, sOnsCh3 = 0;
            for (const auto& e : soloStream) {
                if (e.ccNumber >= 0)
                    continue;
                if (e.noteOn && e.channel == 1)
                    ++sOnsCh1;
                if (e.noteOn && e.channel == 2)
                    ++sOnsCh2;
                if (e.noteOn && e.channel == 3)
                    ++sOnsCh3;
            }
            check(sOnsCh2 > 0 && sOnsCh1 == 0 && sOnsCh3 == 0,
                  "live stream with solo melody plays melody only",
                  std::to_string(sOnsCh1) + "/" + std::to_string(sOnsCh2)
                      + "/" + std::to_string(sOnsCh3) + " ch1/ch2/ch3 note-ons");
        }
    }

    std::printf("%s: %d check(s), %d failure(s)\n",
                g_failures == 0 ? "ALL PASS" : "FAILURES", g_checks, g_failures);
    return g_failures == 0 ? 0 : 1;
}
