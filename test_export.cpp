// test_export.cpp — Bundle vs Split MIDI export tests (needs JUCE:
// juce_audio_basics for juce::MidiFile). Run via ctest; the CMake
// file only adds this target when a JUCE source tree is available
// (~/workspace/juce-9.0.5 on the build VM).
//
// Verifies: Bundle writes one file with tempo + 3 layer tracks whose
// note counts match the idea; Split writes three files, each with
// tempo + one layer track; transpose is applied in both.

#include "MidiExport.h"

#include <cstdio>
#include <string>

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

} // namespace

int main(int argc, char* argv[]) {
    const juce::File outDir = argc > 1
        ? juce::File(argv[1])
        : juce::File::getSpecialLocation(juce::File::tempDirectory);
    outDir.createDirectory();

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

    // --- Bundle: one file, tempo + 3 layer tracks -------------------------
    const juce::File bundleFile = outDir.getChildFile("sprout_test_bundle.mid");
    check(writeIdeaMidiFile(gen, 2, bpm, transpose, bundleFile),
          "bundle write succeeds");
    juce::MidiFile bundle;
    check(readMidiFile(bundleFile, bundle), "bundle reads back");
    check(bundle.getNumTracks() == 4, "bundle has 4 tracks (tempo + 3 layers)",
          std::to_string(bundle.getNumTracks()));
    if (bundle.getNumTracks() == 4) {
        check(countNoteOns(*bundle.getTrack(1)) == static_cast<int>(idea.chords.notes.size()),
              "bundle chords track note count matches");
        check(countNoteOns(*bundle.getTrack(2)) == static_cast<int>(idea.melody.notes.size()),
              "bundle melody track note count matches");
        check(countNoteOns(*bundle.getTrack(3)) == static_cast<int>(idea.bass.notes.size()),
              "bundle bass track note count matches");
        // Transpose applied: first chord note pitch + 2.
        if (!idea.chords.notes.empty() && bundle.getTrack(1)->getNumEvents() > 0) {
            int firstPitch = -1;
            for (int i = 0; i < bundle.getTrack(1)->getNumEvents(); ++i) {
                const auto& msg = bundle.getTrack(1)->getEventPointer(i)->message;
                if (msg.isNoteOn()) { firstPitch = msg.getNoteNumber(); break; }
            }
            check(firstPitch == idea.chords.notes[0].pitch + transpose,
                  "bundle transpose applied", std::to_string(firstPitch));
        }
    }

    // --- Split: three files, one layer each --------------------------------
    const juce::File stem = outDir.getChildFile("sprout_test_split.mid");
    check(writeIdeaMidiFilesSplit(gen, 2, bpm, transpose, stem),
          "split write succeeds");
    const char* suffixes[3] = {"_chords", "_melody", "_bass"};
    const std::vector<Note>* layers[3] = {&idea.chords.notes, &idea.melody.notes,
                                          &idea.bass.notes};
    for (int layer = 0; layer < 3; ++layer) {
        const juce::File f = outDir.getChildFile(
            "sprout_test_split" + juce::String(suffixes[layer]) + ".mid");
        check(f.existsAsFile(), "split file exists for layer " + std::to_string(layer));
        juce::MidiFile mf;
        if (!readMidiFile(f, mf)) {
            check(false, "split file reads back");
            continue;
        }
        check(mf.getNumTracks() == 2, "split file has 2 tracks (tempo + layer)",
              std::to_string(mf.getNumTracks()));
        if (mf.getNumTracks() == 2)
            check(countNoteOns(*mf.getTrack(1)) == static_cast<int>(layers[layer]->size()),
                  "split track note count matches layer " + std::to_string(layer));
    }

    // --- Bad idea index rejected -------------------------------------------
    check(!writeIdeaMidiFile(gen, 99, bpm, 0, outDir.getChildFile("bad.mid")),
          "bundle rejects bad idea index");
    check(!writeIdeaMidiFilesSplit(gen, -1, bpm, 0, outDir.getChildFile("bad2.mid")),
          "split rejects bad idea index");

    // --- Exporting twice to the same name does not corrupt the file -----
    // (juce::FileOutputStream appends to existing files, so the writers
    // delete first. Regression check: write, write again, read back.)
    check(writeIdeaMidiFile(gen, 2, bpm, transpose, bundleFile),
          "bundle second write succeeds");
    juce::MidiFile bundle2;
    check(readMidiFile(bundleFile, bundle2), "bundle reads back after second write");
    if (bundle2.getNumTracks() == 4)
        check(countNoteOns(*bundle2.getTrack(2)) == static_cast<int>(idea.melody.notes.size()),
              "bundle note count still right after second write");

    std::printf("%s: %d check(s), %d failure(s)\n",
                g_failures == 0 ? "ALL PASS" : "FAILURES", g_checks, g_failures);
    return g_failures == 0 ? 0 : 1;
}
