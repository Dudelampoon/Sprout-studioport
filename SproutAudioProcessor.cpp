// SproutAudioProcessor.cpp - see the header for the bus/transport design.

#include "SproutAudioProcessor.h"
#include "MidiDrag.h"
#include "MidiExport.h"
#include "SproutEditor.h"

#include <algorithm>
#include <cmath>

using namespace sprout;

namespace {

std::uint32_t freshSeed() {
    static std::random_device rd;
    static std::mt19937 rng(rd());
    return rng();
}

float paramFloat(const juce::AudioProcessorValueTreeState& apvts, const char* id) {
    if (auto* p = apvts.getRawParameterValue(id))
        return p->load();
    return 0.0f;
}

} // namespace

SproutAudioProcessor::SproutAudioProcessor()
    : AudioProcessor(BusesProperties()
#if SPROUT_FX_VARIANT
                         .withInput("Input", juce::AudioChannelSet::stereo(), true)
#endif
                         .withOutput("Output", juce::AudioChannelSet::stereo(), true)),
      apvts_(*this, nullptr, "Sprout", sprout::createParameterLayout()) {
    // Start with a set of ideas already generated, so the editor has
    // something to draw and the plugin makes MIDI immediately.
    lastBaseSeed_ = freshSeed();
    auto gen = std::make_shared<const Generation>(
        generateIdeas(resolveSettings(settingsFromParams(), lastBaseSeed_), lastBaseSeed_));
    generation_ = gen;
    player_.setGeneration(gen);
}

SproutAudioProcessor::~SproutAudioProcessor() = default;

GenerationSettings SproutAudioProcessor::settingsFromParams() const {
    GenerationSettings s;
    s.tag = static_cast<int>(paramFloat(apvts_, sprout::Param::kTag));
    s.mood = static_cast<int>(paramFloat(apvts_, sprout::Param::kMood));
    s.rootPc = static_cast<int>(paramFloat(apvts_, sprout::Param::kKey));
    s.scale = static_cast<int>(paramFloat(apvts_, sprout::Param::kScale));
    s.keyScaleOn = paramFloat(apvts_, sprout::Param::kKeyScaleOn) > 0.5f;
    const int barsChoice = static_cast<int>(paramFloat(apvts_, sprout::Param::kBars));
    s.bars = barsChoice == 0 ? 4 : 8;
    s.density = paramFloat(apvts_, sprout::Param::kDensity) / 100.0f;
    // Swing param is 0..75 %; the engine wants 0..0.75 of a 16th.
    s.swing = paramFloat(apvts_, sprout::Param::kSwing) / 100.0f;
    return s;
}

sprout::XAssign SproutAudioProcessor::getXAssign() const {
    sprout::XAssign assign;
    for (int slot = 0; slot < 3; ++slot) {
        const int cc = static_cast<int>(paramFloat(apvts_, sprout::Param::kXSlotIds[slot]));
        assign.cc[slot] = std::max(-1, std::min(127, cc));
    }
    return assign;
}

bool SproutAudioProcessor::isLayerLocked(int layer) const {
    if (layer < 0 || layer > 2)
        return false;
    const char* lockIds[3] = {sprout::Param::kChordsLock, sprout::Param::kMelodyLock,
                              sprout::Param::kBassLock};
    return paramFloat(apvts_, lockIds[layer]) > 0.5f;
}

void SproutAudioProcessor::setLayerLocked(int layer, bool locked) {
    if (layer < 0 || layer > 2)
        return;
    const char* lockIds[3] = {sprout::Param::kChordsLock, sprout::Param::kMelodyLock,
                              sprout::Param::kBassLock};
    setParamValue(lockIds[layer], locked ? 1.0f : 0.0f);
}

std::array<bool, 3> SproutAudioProcessor::getLayerLocks() const {
    return {isLayerLocked(0), isLayerLocked(1), isLayerLocked(2)};
}

void SproutAudioProcessor::generateNewIdeas() {
    lastBaseSeed_ = freshSeed();
    const std::array<bool, 3> locks = getLayerLocks();
    const bool anyLock = locks[0] || locks[1] || locks[2];
    std::shared_ptr<const Generation> previous;
    {
        std::lock_guard<std::mutex> lock(generationMutex_);
        previous = pendingGeneration_ ? pendingGeneration_ : generation_;
    }
    // With any lane locked, the new generation reuses the previous
    // generation's (already resolved) settings, so locked notes stay
    // in the same key/scale. Without locks, settings come from the
    // current parameters as before.
    GenerationSettings settings = (anyLock && previous)
        ? previous->settings : resolveSettings(settingsFromParams(), lastBaseSeed_);
    std::shared_ptr<const Generation> gen =
        std::make_shared<const Generation>(generateIdeas(settings, lastBaseSeed_));
    if (anyLock && previous) {
        Generation copy = *gen;
        sprout::applyLayerLocks(copy, *previous, locks);
        gen = std::make_shared<const Generation>(std::move(copy));
    }
    {
        std::lock_guard<std::mutex> lock(generationMutex_);
        pendingGeneration_ = gen;
    }
    // New generation starts on idea 0.
    setParamValue(sprout::Param::kIdea, 0.0f);
}

void SproutAudioProcessor::regenerateWithSameSeed() {
    std::shared_ptr<const Generation> previous;
    {
        std::lock_guard<std::mutex> lock(generationMutex_);
        previous = pendingGeneration_ ? pendingGeneration_ : generation_;
    }
    GenerationSettings settings = resolveSettings(settingsFromParams(), lastBaseSeed_);
    std::shared_ptr<const Generation> gen =
        std::make_shared<const Generation>(generateIdeas(settings, lastBaseSeed_));
    const std::array<bool, 3> locks = getLayerLocks();
    if ((locks[0] || locks[1] || locks[2]) && previous) {
        Generation copy = *gen;
        sprout::applyLayerLocks(copy, *previous, locks);
        gen = std::make_shared<const Generation>(std::move(copy));
    }
    {
        std::lock_guard<std::mutex> lock(generationMutex_);
        pendingGeneration_ = gen;
    }
    // The selected idea stays selected.
}

void SproutAudioProcessor::regenerateInKey(int rootPc, int scale) {
    rootPc = ((rootPc % 12) + 12) % 12;
    scale = scale == kScaleMajor ? kScaleMajor : kScaleMinor;
    setParamValue(sprout::Param::kKey, static_cast<float>(rootPc));
    setParamValue(sprout::Param::kScale, static_cast<float>(scale));
    setParamValue(sprout::Param::kKeyScaleOn, 1.0f);
    // A mood that forces the other scale would silently override the
    // pick (Happy = major, Sad/Dark = minor — see effectiveScale in
    // the engine), so the pick wins and the mood resets to None.
    const int mood = static_cast<int>(paramFloat(apvts_, sprout::Param::kMood));
    if ((mood == kMoodHappy && scale == kScaleMinor)
        || ((mood == kMoodSad || mood == kMoodDark) && scale == kScaleMajor))
        setParamValue(sprout::Param::kMood, 0.0f);
    regenerateWithSameSeed();
}

void SproutAudioProcessor::regenerateRandomKey() {
    setParamValue(sprout::Param::kKeyScaleOn, 0.0f);
    regenerateWithSameSeed();
}

void SproutAudioProcessor::regenerateLayer(int layer) {
    // A locked lane is frozen: REGEN is a no-op (the button is
    // disabled in the editor too; this is the backstop).
    if (isLayerLocked(layer))
        return;
    std::shared_ptr<const Generation> current;
    {
        std::lock_guard<std::mutex> lock(generationMutex_);
        current = pendingGeneration_ ? pendingGeneration_ : generation_;
    }
    if (!current)
        return;
    Generation copy = *current; // cheap: 8 ideas of small note lists
    // Re-roll against the generation's own (resolved) settings, so a
    // random key/scale stays put.
    sprout::regenerateLayer(copy.ideas[static_cast<size_t>(getCurrentIdea())],
                            layer, current->settings);
    {
        std::lock_guard<std::mutex> lock(generationMutex_);
        pendingGeneration_ = std::make_shared<const Generation>(std::move(copy));
    }
}

void SproutAudioProcessor::mutateGeneration(
    const std::function<void(sprout::Generation&)>& fn) {
    std::shared_ptr<const Generation> current;
    {
        std::lock_guard<std::mutex> lock(generationMutex_);
        current = pendingGeneration_ ? pendingGeneration_ : generation_;
    }
    if (!current)
        return;
    Generation copy = *current;
    fn(copy);
    {
        std::lock_guard<std::mutex> lock(generationMutex_);
        pendingGeneration_ = std::make_shared<const Generation>(std::move(copy));
    }
}

bool SproutAudioProcessor::applyNoteEdit(int ideaIndex, int layer, int noteIndex,
                                         const sprout::Note& newNote) {
    if (ideaIndex < 0 || ideaIndex >= Generation::kNumIdeas || layer < 0 || layer > 2)
        return false;
    bool ok = false;
    mutateGeneration([&](Generation& gen) {
        Idea& idea = gen.ideas[static_cast<size_t>(ideaIndex)];
        Layer* layers[3] = {&idea.chords, &idea.melody, &idea.bass};
        Layer& l = *layers[layer];
        if (noteIndex < 0 || noteIndex >= static_cast<int>(l.notes.size()))
            return;
        Note& n = l.notes[static_cast<size_t>(noteIndex)];
        const double loopBeats = loopLengthBeats(gen.settings);
        const double start = snapBeat(newNote.startBeats);
        const double length = std::max(0.25, snapBeat(newNote.lengthBeats));
        if (start < 0.0 || start >= loopBeats || start + length > loopBeats + 1e-9)
            return;
        n.pitch = snapPitchToScale(newNote.pitch, gen.settings.rootPc, gen.settings.scale);
        n.startBeats = start;
        n.lengthBeats = length;
        n.velocity = std::max(1, std::min(127, newNote.velocity));
        std::sort(l.notes.begin(), l.notes.end(),
                  [](const Note& a, const Note& b) { return a.startBeats < b.startBeats; });
        ok = true;
    });
    return ok;
}

bool SproutAudioProcessor::addNoteToIdea(int ideaIndex, int layer, const sprout::Note& note) {
    if (ideaIndex < 0 || ideaIndex >= Generation::kNumIdeas || layer < 0 || layer > 2)
        return false;
    bool ok = false;
    mutateGeneration([&](Generation& gen) {
        Idea& idea = gen.ideas[static_cast<size_t>(ideaIndex)];
        Layer* layers[3] = {&idea.chords, &idea.melody, &idea.bass};
        // addNoteToLayer snaps the pitch to the scale and the start to
        // the 16th grid.
        ok = addNoteToLayer(*layers[layer], note, gen.settings.rootPc,
                            gen.settings.scale, loopLengthBeats(gen.settings));
    });
    return ok;
}

bool SproutAudioProcessor::deleteNoteFromIdea(int ideaIndex, int layer, int noteIndex) {
    if (ideaIndex < 0 || ideaIndex >= Generation::kNumIdeas || layer < 0 || layer > 2)
        return false;
    bool ok = false;
    mutateGeneration([&](Generation& gen) {
        Idea& idea = gen.ideas[static_cast<size_t>(ideaIndex)];
        Layer* layers[3] = {&idea.chords, &idea.melody, &idea.bass};
        ok = deleteNoteFromLayer(*layers[layer], noteIndex);
    });
    return ok;
}

void SproutAudioProcessor::setBarsAndReshape(int bars) {
    bars = bars == 8 ? 8 : 4;
    setParamValue(sprout::Param::kBars, bars == 8 ? 1.0f : 0.0f);
    mutateGeneration([bars](Generation& gen) {
        const int oldBars = gen.settings.bars;
        if (oldBars == bars)
            return;
        gen.settings.bars = bars;
        const double newLoop = static_cast<double>(bars) * 4.0;
        for (auto& idea : gen.ideas) {
            Layer* layers[3] = {&idea.chords, &idea.melody, &idea.bass};
            for (auto* layer : layers) {
                if (bars == 8 && oldBars == 4) {
                    // Grow: repeat bars 1-4 into bars 5-8.
                    std::vector<Note> extra;
                    for (const auto& n : layer->notes) {
                        Note m = n;
                        m.startBeats += 16.0;
                        extra.push_back(m);
                    }
                    layer->notes.insert(layer->notes.end(), extra.begin(), extra.end());
                    std::sort(layer->notes.begin(), layer->notes.end(),
                              [](const Note& a, const Note& b) {
                                  return a.startBeats < b.startBeats;
                              });
                } else if (bars == 4 && oldBars == 8) {
                    // Shrink: drop everything past bar 4.
                    std::vector<Note> kept;
                    for (const auto& n : layer->notes) {
                        if (n.startBeats < 16.0) {
                            Note m = n;
                            if (m.startBeats + m.lengthBeats > 16.0)
                                m.lengthBeats = 16.0 - m.startBeats;
                            if (m.lengthBeats >= 0.25)
                                kept.push_back(m);
                        }
                    }
                    layer->notes = kept;
                }
            }
        }
        (void) newLoop;
    });
}

int SproutAudioProcessor::getCurrentIdea() const {
    return static_cast<int>(paramFloat(apvts_, sprout::Param::kIdea));
}

std::shared_ptr<const Generation> SproutAudioProcessor::getGeneration() const {
    std::lock_guard<std::mutex> lock(generationMutex_);
    return pendingGeneration_ ? pendingGeneration_ : generation_;
}

void SproutAudioProcessor::setParamValue(const char* paramId, float value) {
    if (auto* param = apvts_.getParameter(paramId))
        param->setValueNotifyingHost(param->convertTo0to1(value));
}

void SproutAudioProcessor::applyPendingGeneration() {
    std::shared_ptr<const Generation> next;
    {
        std::lock_guard<std::mutex> lock(generationMutex_);
        next = pendingGeneration_;
        pendingGeneration_.reset();
    }
    if (next) {
        generation_ = next;
        player_.setGeneration(next);
    }
}

void SproutAudioProcessor::prepareToPlay(double sampleRate, int /*samplesPerBlock*/) {
    player_.setBpm(paramFloat(apvts_, sprout::Param::kBpm));
    synth_.prepare(sampleRate);
    setLatencySamples(0);
}

void SproutAudioProcessor::releaseResources() {
    synth_.reset();
}

bool SproutAudioProcessor::isBusesLayoutSupported(const BusesLayout& layouts) const {
    // Instrument: no input, stereo out. Fx variant: stereo in and out
    // (the input is not passed through — Sprout generates, it does not
    // process; this layout exists so effect slots accept it).
#if SPROUT_FX_VARIANT
    return layouts.getMainInputChannelSet() == juce::AudioChannelSet::stereo()
        && layouts.getMainOutputChannelSet() == juce::AudioChannelSet::stereo();
#else
    return layouts.getMainInputChannelSet().isDisabled()
        && layouts.getMainOutputChannelSet() == juce::AudioChannelSet::stereo();
#endif
}

void SproutAudioProcessor::processBlock(juce::AudioBuffer<float>& buffer,
                                        juce::MidiBuffer& midiMessages) {
    juce::ScopedNoDenormals noDenormals;
    applyPendingGeneration();

    const int numSamples = buffer.getNumSamples();
    if (numSamples <= 0)
        return;

    // --- Parameters -> player (audio thread) ---
    const int ideaParam = static_cast<int>(paramFloat(apvts_, sprout::Param::kIdea));
    player_.setSelectedIdea(ideaParam);
    player_.setLayerEnabled(0, paramFloat(apvts_, sprout::Param::kChordsOn) > 0.5f);
    player_.setLayerEnabled(1, paramFloat(apvts_, sprout::Param::kMelodyOn) > 0.5f);
    player_.setLayerEnabled(2, paramFloat(apvts_, sprout::Param::kBassOn) > 0.5f);
    player_.setLayerSolo(soloLayer_.load());
    const char* transposeIds[3] = {sprout::Param::kChordsTranspose,
                                   sprout::Param::kMelodyTranspose,
                                   sprout::Param::kBassTranspose};
    const char* velTrimIds[3] = {sprout::Param::kChordsVelTrim,
                                 sprout::Param::kMelodyVelTrim,
                                 sprout::Param::kBassVelTrim};
    for (int layer = 0; layer < 3; ++layer) {
        player_.setLayerTranspose(layer, static_cast<int>(paramFloat(apvts_, transposeIds[layer])));
        player_.setLayerVelocityTrim(layer, static_cast<int>(paramFloat(apvts_, velTrimIds[layer])));
    }
    player_.setTranspose(static_cast<int>(paramFloat(apvts_, sprout::Param::kTranspose)));
    const float morph = paramFloat(apvts_, sprout::Param::kMorph);
    player_.setMorph(morph);
    player_.setXAssign(getXAssign());

    // --- Transport ---
    // Host playing with a ppq position wins (Cubasis/AUM through
    // StudioPort, if it forwards transport). Otherwise the PLAY button
    // runs the internal preview clock — StudioPort standalone may give
    // no playhead, a stopped one, or a ppq that never moves.
    double ppq = internalPpq_;
    double bpm = paramFloat(apvts_, sprout::Param::kBpm);
    bool playing = false;
    bool usingHost = false;
    if (auto* playHead = getPlayHead()) {
        if (auto pos = playHead->getPosition()) {
            if (pos->getIsPlaying() && pos->getPpqPosition()) {
                ppq = *pos->getPpqPosition();
                if (pos->getBpm() && *pos->getBpm() > 0.0)
                    bpm = *pos->getBpm();
                playing = true;
                usingHost = true;
            }
        }
    }
    if (!usingHost)
        playing = standalonePlaying_.load();
    player_.setBpm(bpm);
    lastBpm_.store(bpm);
    lastIsPlaying_.store(playing);

    // Incoming host MIDI (e.g. StudioPort's keyboard) plays the melody
    // preview sound. It is left in the MIDI buffer exactly as v7 left
    // it; only a copy is taken for the synth.
    std::vector<ScheduledEvent> incoming;
    for (const auto meta : midiMessages) {
        const auto m = meta.getMessage();
        if (m.isNoteOn())
            incoming.push_back(ScheduledEvent{meta.samplePosition, m.getNoteNumber(),
                                              static_cast<int>(m.getVelocity()), true,
                                              1, 2, -1, 0});
        else if (m.isNoteOff())
            incoming.push_back(ScheduledEvent{meta.samplePosition, m.getNoteNumber(),
                                              0, false, 1, 2, -1, 0});
    }

    // --- Schedule the ideas -> MIDI (primary output, exactly as v7) ---
    const double sampleRate = getSampleRate();
    auto events = player_.process(ppq, playing, sampleRate, numSamples);

    for (const auto& e : events) {
        if (e.ccNumber >= 0) {
            midiMessages.addEvent(
                juce::MidiMessage::controllerEvent(e.channel, e.ccNumber, e.ccValue),
                e.sampleOffset);
        } else if (e.noteOn) {
            midiMessages.addEvent(juce::MidiMessage::noteOn(e.channel, e.pitch,
                                                            static_cast<juce::uint8>(e.velocity)),
                                  e.sampleOffset);
        } else {
            midiMessages.addEvent(juce::MidiMessage::noteOff(e.channel, e.pitch), e.sampleOffset);
        }
    }

    // --- Audio: built-in preview sounds only. SOUNDS OFF is silent and
    // does not touch the MIDI above in any way.
    if (paramFloat(apvts_, sprout::Param::kSoundsOn) > 0.5f
        && buffer.getNumChannels() >= 2) {
        auto synthEvents = events;
        synthEvents.insert(synthEvents.end(), incoming.begin(), incoming.end());
        std::stable_sort(synthEvents.begin(), synthEvents.end(),
                         [](const ScheduledEvent& a, const ScheduledEvent& b) {
                             return a.sampleOffset < b.sampleOffset;
                         });
        synth_.setMorph(morph);
        synth_.render(buffer.getWritePointer(0), buffer.getWritePointer(1),
                      numSamples, synthEvents);
        for (int ch = 2; ch < buffer.getNumChannels(); ++ch)
            buffer.clear(ch, 0, numSamples);
    } else {
        synth_.reset();
        buffer.clear();
    }
    if (!usingHost && playing && sampleRate > 0.0)
        internalPpq_ += static_cast<double>(numSamples) / sampleRate * (bpm / 60.0);

    // Editor mirrors.
    lastLoopPos_.store(player_.getLoopPositionBeats(ppq));
    currentBarMirror_.store(player_.getCurrentBar(ppq));
}

bool SproutAudioProcessor::exportCurrentIdeaMidi(const juce::File& file) const {
    auto gen = getGeneration();
    if (!gen)
        return false;
    const double bpm = paramFloat(apvts_, sprout::Param::kBpm);
    const int transpose = static_cast<int>(paramFloat(apvts_, sprout::Param::kTranspose));
    return writeIdeaMidiFile(*gen, getCurrentIdea(), bpm, transpose, file);
}

bool SproutAudioProcessor::exportCurrentIdeaMidiSplit(const juce::File& stemFile) const {
    auto gen = getGeneration();
    if (!gen)
        return false;
    const double bpm = paramFloat(apvts_, sprout::Param::kBpm);
    const int transpose = static_cast<int>(paramFloat(apvts_, sprout::Param::kTranspose));
    return writeIdeaMidiFilesSplit(*gen, getCurrentIdea(), bpm, transpose, stemFile);
}

std::array<bool, 3> SproutAudioProcessor::getAudibleLayers() const {
    // Solo wins: only the soloed lane is audible. Otherwise a lane is
    // audible when its power (On) parameter is on.
    const int solo = soloLayer_.load();
    std::array<bool, 3> audible{};
    if (solo >= 0 && solo < 3) {
        audible[static_cast<size_t>(solo)] = true;
        return audible;
    }
    const char* onIds[3] = {sprout::Param::kChordsOn, sprout::Param::kMelodyOn,
                            sprout::Param::kBassOn};
    for (int layer = 0; layer < 3; ++layer)
        audible[static_cast<size_t>(layer)] =
            paramFloat(apvts_, onIds[layer]) > 0.5f;
    return audible;
}

juce::File SproutAudioProcessor::prepareDragMidiFile(int layer) const {
    auto gen = getGeneration();
    if (!gen)
        return {};
    const double bpm = paramFloat(apvts_, sprout::Param::kBpm);
    const int transpose = static_cast<int>(paramFloat(apvts_, sprout::Param::kTranspose));
    if (layer == sprout::kDragBundle) {
        // v6: drag what you hear — only the audible lanes go in.
        const auto audible = getAudibleLayers();
        if (!audible[0] && !audible[1] && !audible[2]) {
            // Nothing audible: no file, no drag, and the status text
            // says so until something is audible again.
            dragRefusedHint_.store(true);
            return {};
        }
        const juce::File f = sprout::writeDragMidiFile(
            *gen, getCurrentIdea(), bpm, transpose, layer, audible);
        if (f != juce::File{})
            dragRefusedHint_.store(false);
        return f;
    }
    // Per-lane drag: always that lane, even if it is muted or soloed
    // out — the lane strip is an explicit "give me this lane" gesture.
    const juce::File f = sprout::writeDragMidiFile(*gen, getCurrentIdea(), bpm,
                                                  transpose, layer);
    if (f != juce::File{})
        dragRefusedHint_.store(false);
    return f;
}

juce::String SproutAudioProcessor::getStatusText() const {
    // v6: after a refused Bundle drag (all lanes muted), the status
    // label says so — until something is audible again, when the hint
    // self-clears and the normal text returns. The editor's timer
    // refreshes the label from here, so no editor change is needed.
    if (dragRefusedHint_.load()) {
        const auto audible = getAudibleLayers();
        if (!audible[0] && !audible[1] && !audible[2])
            return "All lanes muted — nothing to drag";
        dragRefusedHint_.store(false);
    }
    juce::String text = "Idea " + juce::String(getCurrentIdea() + 1) + "/8";
    text += " - Bar " + juce::String(currentBarMirror_.load() + 1);
    text += lastIsPlaying_.load() ? " - Playing" : " - Stopped";
    return text;
}

juce::String SproutAudioProcessor::getCurrentIdeaName() const {
    auto gen = getGeneration();
    if (!gen)
        return {};
    const int idea = getCurrentIdea();
    if (idea < 0 || idea >= Generation::kNumIdeas)
        return {};
    return juce::String(ideaName(gen->ideas[static_cast<size_t>(idea)].seed));
}

namespace {

// Serialize one layer's notes into an XmlElement.
juce::XmlElement* layerToXml(const Layer& layer) {
    auto* el = new juce::XmlElement("layer");
    for (const auto& n : layer.notes) {
        auto* noteEl = new juce::XmlElement("n");
        noteEl->setAttribute("p", n.pitch);
        noteEl->setAttribute("s", n.startBeats);
        noteEl->setAttribute("l", n.lengthBeats);
        noteEl->setAttribute("v", n.velocity);
        el->addChildElement(noteEl);
    }
    return el;
}

void xmlToLayer(juce::XmlElement* el, Layer& layer) {
    if (el == nullptr)
        return;
    layer.notes.clear();
    for (auto* noteEl : el->getChildIterator()) {
        if (!noteEl->hasTagName("n"))
            continue;
        Note n;
        n.pitch = noteEl->getIntAttribute("p", 60);
        n.startBeats = noteEl->getDoubleAttribute("s", 0.0);
        n.lengthBeats = noteEl->getDoubleAttribute("l", 0.25);
        n.velocity = noteEl->getIntAttribute("v", 90);
        layer.notes.push_back(n);
    }
}

} // namespace

void SproutAudioProcessor::getStateInformation(juce::MemoryBlock& destData) {
    auto state = apvts_.copyState();
    // The ideas themselves are not parameters - store the seed so the
    // exact generation can be rebuilt on load.
    state.setProperty("sproutSeed", static_cast<int>(lastBaseSeed_), nullptr);
    // Piano-roll edits are not in the seed: store every idea's notes
    // so edits survive a project save/load.
    auto gen = getGeneration();
    if (gen) {
        auto* ideasEl = new juce::XmlElement("ideas");
        for (int i = 0; i < Generation::kNumIdeas; ++i) {
            auto* ideaEl = new juce::XmlElement("idea");
            ideaEl->setAttribute("index", i);
            const Idea& idea = gen->ideas[static_cast<size_t>(i)];
            const Layer* layers[3] = {&idea.chords, &idea.melody, &idea.bass};
            for (int layer = 0; layer < 3; ++layer) {
                auto* layerEl = layerToXml(*layers[layer]);
                layerEl->setAttribute("index", layer);
                ideaEl->addChildElement(layerEl);
            }
            ideasEl->addChildElement(ideaEl);
        }
        juce::ValueTree ideasTree = juce::ValueTree::fromXml(*ideasEl);
        delete ideasEl;
        state.appendChild(ideasTree, nullptr);
    }
    std::unique_ptr<juce::XmlElement> xml(state.createXml());
    copyXmlToBinary(*xml, destData);
}

void SproutAudioProcessor::setStateInformation(const void* data, int sizeInBytes) {
    std::unique_ptr<juce::XmlElement> xml(getXmlFromBinary(data, sizeInBytes));
    if (xml == nullptr)
        return;
    auto state = juce::ValueTree::fromXml(*xml);
    if (!state.isValid())
        return;
    apvts_.replaceState(state);
    const int seedProp = state.getProperty("sproutSeed", -1);
    lastBaseSeed_ = seedProp >= 0 ? static_cast<std::uint32_t>(seedProp) : freshSeed();
    auto gen = std::make_shared<Generation>(
        generateIdeas(resolveSettings(settingsFromParams(), lastBaseSeed_), lastBaseSeed_));
    // Restore piano-roll edits (notes stored in the state).
    const auto ideasTree = state.getChildWithName("ideas");
    if (ideasTree.isValid()) {
        // The ideas were saved as a ValueTree built from XmlElements;
        // convert back so xmlToLayer can read them.
        if (auto ideasXml = ideasTree.createXml()) {
            for (auto* ideaEl : ideasXml->getChildIterator()) {
                if (!ideaEl->hasTagName("idea"))
                    continue;
                const int idx = ideaEl->getIntAttribute("index", -1);
                if (idx < 0 || idx >= Generation::kNumIdeas)
                    continue;
                Idea& idea = gen->ideas[static_cast<size_t>(idx)];
                Layer* layers[3] = {&idea.chords, &idea.melody, &idea.bass};
                for (auto* layerEl : ideaEl->getChildIterator()) {
                    if (!layerEl->hasTagName("layer"))
                        continue;
                    const int layerIdx = layerEl->getIntAttribute("index", -1);
                    if (layerIdx < 0 || layerIdx > 2)
                        continue;
                    xmlToLayer(layerEl, *layers[layerIdx]);
                }
            }
        }
    }
    {
        std::lock_guard<std::mutex> lock(generationMutex_);
        pendingGeneration_ = gen;
    }
}

// Factory function required by JUCE.
juce::AudioProcessor* JUCE_CALLTYPE createPluginFilter() {
    return new SproutAudioProcessor();
}

juce::AudioProcessorEditor* SproutAudioProcessor::createEditor() {
    return new SproutEditor(*this);
}
