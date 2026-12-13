// MidiDrag.cpp — see the header.

#include "MidiDrag.h"
#include "MidiExport.h"

namespace sprout {

namespace {

bool isFileNameChar(juce::juce_wchar c) {
    return (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z')
        || (c >= '0' && c <= '9') || c == '-';
}

juce::String sanitiseForFileName(const juce::String& text) {
    juce::String out;
    for (const auto c : text) {
        if (c == ' ' || c == '_')
            out += '-';
        else if (isFileNameChar(c))
            out += c;
        // Anything else (apostrophes, punctuation) is dropped.
    }
    // Collapse runs of '-' and trim leading/trailing ones.
    juce::String clean;
    bool lastDash = true; // trims a leading '-'
    for (const auto c : out) {
        if (c == '-') {
            if (!lastDash)
                clean += '-';
            lastDash = true;
        } else {
            clean += c;
            lastDash = false;
        }
    }
    while (clean.endsWithChar('-'))
        clean = clean.dropLastCharacters(1);
    return clean;
}

const char* layerSuffix(int layer) {
    switch (layer) {
        case 0: return "-chords";
        case 1: return "-melody";
        case 2: return "-bass";
        default: return "";
    }
}

} // namespace

juce::File dragTempDirectory() {
    return juce::File::getSpecialLocation(juce::File::tempDirectory)
        .getChildFile("SproutDrag");
}

juce::String dragFileName(const Generation& generation, int ideaIndex, int layer) {
    juce::String base = "Sprout";
    if (ideaIndex >= 0 && ideaIndex < Generation::kNumIdeas) {
        const juce::String name = sanitiseForFileName(
            ideaName(generation.ideas[static_cast<size_t>(ideaIndex)].seed));
        if (name.isNotEmpty())
            base += "-" + name;
    }
    if (layer >= 0 && layer <= 2)
        base += layerSuffix(layer);
    return base + ".mid";
}

juce::File writeDragMidiFile(const Generation& generation, int ideaIndex,
                             double bpm, int transposeSemitones, int layer,
                             const std::array<bool, 3>& include) {
    if (ideaIndex < 0 || ideaIndex >= Generation::kNumIdeas)
        return {};
    if (layer != kDragBundle && (layer < 0 || layer > 2))
        return {};
    // v6: a Bundle with nothing audible writes nothing — no file, no
    // drag. (The processor checks this first too; this is the guard
    // for any direct caller, e.g. the iOS fileProvider path.)
    if (layer == kDragBundle && !include[0] && !include[1] && !include[2])
        return {};

    const juce::File dir = dragTempDirectory();
    if (!dir.createDirectory())
        return {};

    // Unique among live files: the plain name first, then -2, -3...
    // (a drag file is deleted when its drag ends, so a collision only
    // happens if two drags overlap).
    const juce::String stem = dragFileName(generation, ideaIndex, layer)
        .upToLastOccurrenceOf(".mid", false, false);
    juce::File file = dir.getChildFile(stem + ".mid");
    for (int suffix = 2; file.existsAsFile(); ++suffix)
        file = dir.getChildFile(stem + "-" + juce::String(suffix) + ".mid");

    bool ok = false;
    if (layer == kDragBundle) {
        // v6: only the audible lanes go in the Bundle file.
        ok = writeIdeaMidiFileMasked(generation, ideaIndex, bpm,
                                     transposeSemitones, file, include);
    } else {
        const Idea& idea = generation.ideas[static_cast<size_t>(ideaIndex)];
        const Layer* layers[3] = {&idea.chords, &idea.melody, &idea.bass};
        const int channels[3] = {1, 2, 3};
        ok = writeOneLayerMidiFile(*layers[layer], channels[layer], bpm,
                                   transposeSemitones, file);
    }
    if (!ok)
        return {};
    return file;
}

void deleteDragMidiFile(const juce::File& file) {
    if (file == juce::File{})
        return;
    file.deleteFile();
}

} // namespace sprout
