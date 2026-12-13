// MidiExport.cpp — see the header.

#include "MidiExport.h"

#include <algorithm>
#include <cmath>

namespace sprout {

namespace {

constexpr int kTicksPerQuarter = 480;

void addLayerToTrack(juce::MidiMessageSequence& track, const Layer& layer,
                     int channel, int transposeSemitones) {
    for (const Note& note : layer.notes) {
        const int pitch = std::max(0, std::min(127, note.pitch + transposeSemitones));
        const double startTick = note.startBeats * kTicksPerQuarter;
        const double endTick = (note.startBeats + note.lengthBeats) * kTicksPerQuarter;
        track.addEvent(juce::MidiMessage::noteOn(channel, pitch,
                                                 static_cast<juce::uint8>(note.velocity)),
                       startTick);
        track.addEvent(juce::MidiMessage::noteOff(channel, pitch), endTick);
    }
    track.updateMatchedPairs();
}

} // namespace

bool writeIdeaMidiFile(const Generation& generation, int ideaIndex,
                       double bpm, int transposeSemitones,
                       const juce::File& file) {
    return writeIdeaMidiFileMasked(generation, ideaIndex, bpm,
                                   transposeSemitones, file, {true, true, true});
}

bool writeIdeaMidiFileMasked(const Generation& generation, int ideaIndex,
                             double bpm, int transposeSemitones,
                             const juce::File& file,
                             const std::array<bool, 3>& include) {
    if (ideaIndex < 0 || ideaIndex >= Generation::kNumIdeas)
        return false;
    const Idea& idea = generation.ideas[static_cast<size_t>(ideaIndex)];

    juce::MidiFile midiFile;
    midiFile.setTicksPerQuarterNote(kTicksPerQuarter);

    // Track 0: tempo.
    juce::MidiMessageSequence tempoTrack;
    const double secondsPerQuarter = 60.0 / std::max(30.0, bpm);
    const int microsecondsPerQuarter =
        static_cast<int>(std::lround(secondsPerQuarter * 1.0e6));
    tempoTrack.addEvent(juce::MidiMessage::tempoMetaEvent(microsecondsPerQuarter), 0.0);
    midiFile.addTrack(tempoTrack);

    // Only the included layers get a track: an excluded lane leaves
    // no empty clip behind in the host. (The plain writer includes
    // all three, so the file layout there is unchanged.)
    const Layer* layers[3] = {&idea.chords, &idea.melody, &idea.bass};
    const int channels[3] = {1, 2, 3};
    for (int layer = 0; layer < 3; ++layer) {
        if (!include[static_cast<size_t>(layer)])
            continue;
        juce::MidiMessageSequence track;
        addLayerToTrack(track, *layers[layer], channels[layer], transposeSemitones);
        midiFile.addTrack(track);
    }

    // NOTE: juce::FileOutputStream APPENDS to an existing file (it
    // opens O_RDWR without O_TRUNC), so delete first or a second
    // export to the same name corrupts the file.
    file.deleteFile();
    juce::FileOutputStream stream(file);
    if (!stream.openedOk())
        return false;
    return midiFile.writeTo(stream);
}

bool writeOneLayerMidiFile(const Layer& layer, int channel, double bpm,
                           int transposeSemitones, const juce::File& file) {
    juce::MidiFile midiFile;
    midiFile.setTicksPerQuarterNote(kTicksPerQuarter);

    juce::MidiMessageSequence tempoTrack;
    const double secondsPerQuarter = 60.0 / std::max(30.0, bpm);
    const int microsecondsPerQuarter =
        static_cast<int>(std::lround(secondsPerQuarter * 1.0e6));
    tempoTrack.addEvent(juce::MidiMessage::tempoMetaEvent(microsecondsPerQuarter), 0.0);
    midiFile.addTrack(tempoTrack);

    juce::MidiMessageSequence layerTrack;
    addLayerToTrack(layerTrack, layer, channel, transposeSemitones);
    midiFile.addTrack(layerTrack);

    // See writeIdeaMidiFile: FileOutputStream appends, so delete first.
    file.deleteFile();
    juce::FileOutputStream stream(file);
    if (!stream.openedOk())
        return false;
    return midiFile.writeTo(stream);
}

bool writeIdeaMidiFilesSplit(const Generation& generation, int ideaIndex,
                             double bpm, int transposeSemitones,
                             const juce::File& stemFile) {
    if (ideaIndex < 0 || ideaIndex >= Generation::kNumIdeas)
        return false;
    const Idea& idea = generation.ideas[static_cast<size_t>(ideaIndex)];
    const juce::File stem = stemFile.withFileExtension("");
    const juce::String base = stem.getFullPathName();
    bool ok = true;
    ok = writeOneLayerMidiFile(idea.chords, 1, bpm, transposeSemitones,
                               juce::File(base + "_chords.mid")) && ok;
    ok = writeOneLayerMidiFile(idea.melody, 2, bpm, transposeSemitones,
                               juce::File(base + "_melody.mid")) && ok;
    ok = writeOneLayerMidiFile(idea.bass, 3, bpm, transposeSemitones,
                               juce::File(base + "_bass.mid")) && ok;
    return ok;
}

} // namespace sprout
