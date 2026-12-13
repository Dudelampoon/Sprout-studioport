// PatternPlayer.cpp — see the header for the behaviour contract.

#include "PatternPlayer.h"

#include <algorithm>
#include <cmath>

namespace sprout {

namespace {

int clampPitch(int pitch) { return std::max(0, std::min(127, pitch)); }

int clampVelocity(int v) { return std::max(1, std::min(127, v)); }

} // namespace

void PatternPlayer::setGeneration(std::shared_ptr<const Generation> generation) {
    generation_ = generation;
    pendingIdea_ = -1;
    if (currentIdea_ >= Generation::kNumIdeas)
        currentIdea_ = 0;
    // Kill anything still sounding from the old generation; the offs go
    // out at the start of the next process() call.
    for (const auto& [key, end] : activeNotes_) {
        (void) end;
        pendingOffs_.push_back(ScheduledEvent{0, key.second, 0, false, 0, key.first, -1, 0});
    }
    activeNotes_.clear();
}

void PatternPlayer::setSelectedIdea(int index) {
    if (!generation_)
        return;
    index = std::max(0, std::min(Generation::kNumIdeas - 1, index));
    if (index == currentIdea_) {
        pendingIdea_ = -1;
        return;
    }
    pendingIdea_ = index;
}

void PatternPlayer::setLayerEnabled(int layer, bool enabled) {
    if (layer >= 0 && layer < 3)
        layerEnabled_[layer] = enabled;
}

void PatternPlayer::setLayerSolo(int layer) {
    soloLayer_ = (layer >= 0 && layer < 3) ? layer : -1;
}

void PatternPlayer::setLayerTranspose(int layer, int semitones) {
    if (layer >= 0 && layer < 3)
        layerTranspose_[layer] = std::max(-12, std::min(12, semitones));
}

void PatternPlayer::setLayerVelocityTrim(int layer, int trim) {
    if (layer >= 0 && layer < 3)
        layerVelocityTrim_[layer] = std::max(0, std::min(127, trim));
}

void PatternPlayer::setXAssign(const XAssign& assign) {
    xAssign_ = assign;
    for (int i = 0; i < 3; ++i)
        xAssign_.cc[i] = std::max(-1, std::min(127, xAssign_.cc[i]));
}

bool PatternPlayer::layerEffectivelyEnabled(int layer) const {
    if (!layerEnabled_[layer])
        return false;
    if (soloLayer_ >= 0 && soloLayer_ != layer)
        return false;
    return true;
}

void PatternPlayer::killLayerNotes(int layer, std::vector<ScheduledEvent>& out,
                                   int sampleOffset) {
    const int channel = layer + 1;
    for (auto it = activeNotes_.begin(); it != activeNotes_.end();) {
        if (it->first.first == channel) {
            out.push_back(ScheduledEvent{sampleOffset, it->first.second, 0, false, layer,
                                         channel, -1, 0});
            it = activeNotes_.erase(it);
        } else {
            ++it;
        }
    }
}

void PatternPlayer::setTranspose(int semitones) {
    transpose_ = std::max(-12, std::min(12, semitones));
}

void PatternPlayer::setMorph(float morph) {
    morph_ = std::max(0.0f, std::min(1.0f, morph));
}

double PatternPlayer::loopBeats() const {
    if (!generation_)
        return 16.0;
    return loopLengthBeats(generation_->settings);
}

double PatternPlayer::getLoopPositionBeats(double ppqPosition) const {
    const double loop = loopBeats();
    double pos = std::fmod(ppqPosition, loop);
    if (pos < 0.0)
        pos += loop;
    return pos;
}

int PatternPlayer::getCurrentBar(double ppqPosition) const {
    return static_cast<int>(getLoopPositionBeats(ppqPosition) / 4.0);
}

void PatternPlayer::killActiveNotes(std::vector<ScheduledEvent>& out, int sampleOffset) {
    for (const auto& [key, end] : activeNotes_) {
        (void) end;
        out.push_back(ScheduledEvent{sampleOffset, key.second, 0, false, 0, key.first, -1, 0});
    }
    activeNotes_.clear();
}

void PatternPlayer::collectSegment(const Idea& idea, double segStart, double segEnd,
                                   double blockStartPpq, double blockBeats, int numSamples,
                                   std::vector<ScheduledEvent>& out) {
    const double loop = loopBeats();
    const auto toOffset = [&](double absBeat) {
        const double frac = (absBeat - blockStartPpq) / blockBeats;
        return std::max(0, std::min(numSamples - 1,
                                    static_cast<int>(std::floor(frac * numSamples))));
    };

    const Layer* layers[3] = {&idea.chords, &idea.melody, &idea.bass};
    const int channels[3] = {1, 2, 3};

    for (int layer = 0; layer < 3; ++layer) {
        if (!layerEffectivelyEnabled(layer))
            continue;
        for (const Note& note : layers[layer]->notes) {
            // Absolute start of this note in the cycle containing segStart.
            const double cycleBase = std::floor(segStart / loop) * loop;
            double absStart = cycleBase + note.startBeats;
            if (absStart < segStart)
                absStart += loop;
            if (absStart >= segEnd)
                continue;

            // Global X/Y transpose + the layer's own transpose.
            const int pitch = clampPitch(note.pitch + transpose_ + layerTranspose_[layer]);
            // Velocity: per-layer trim (100 = as written), then the X
            // morph thins melody/chords slightly (small velocity scaling).
            int velocity = note.velocity;
            velocity = clampVelocity(static_cast<int>(std::round(
                static_cast<float>(velocity)
                    * static_cast<float>(layerVelocityTrim_[layer]) / 100.0f)));
            if (layer != 2) // morph thins melody/chords slightly
                velocity = clampVelocity(static_cast<int>(std::round(
                    static_cast<float>(velocity) * (1.0f - 0.25f * morph_))));
            const int offset = toOffset(absStart);
            const double absEnd = absStart + note.lengthBeats;
            const std::pair<int, int> key{channels[layer], pitch};

            // Retrigger: if this pitch is already sounding, turn it off
            // first so the new note-on isn't swallowed.
            const auto existing = activeNotes_.find(key);
            if (existing != activeNotes_.end()) {
                out.push_back(ScheduledEvent{offset, pitch, 0, false, layer, channels[layer], -1, 0});
                activeNotes_.erase(existing);
            }

            out.push_back(ScheduledEvent{offset, pitch, velocity, true, layer, channels[layer], -1, 0});
            // Note-off: emit now if it falls inside this block, otherwise
            // remember it (it may land in a later block, or past the loop
            // end — absolute beats handle the wrap).
            if (absEnd < segEnd && absEnd >= segStart) {
                out.push_back(ScheduledEvent{toOffset(absEnd), pitch, 0, false, layer, channels[layer], -1, 0});
            } else {
                activeNotes_[key] = absEnd;
            }
        }
    }

    // Note-offs for notes started in earlier blocks whose end falls here.
    for (auto it = activeNotes_.begin(); it != activeNotes_.end();) {
        const double end = it->second;
        if (end >= segStart && end < segEnd) {
            out.push_back(ScheduledEvent{toOffset(end), it->first.second, 0, false, 0,
                                         it->first.first, -1, 0});
            it = activeNotes_.erase(it);
        } else {
            ++it;
        }
    }
}

std::vector<ScheduledEvent> PatternPlayer::process(double ppqPosition, bool isPlaying,
                                                   double sampleRate, int numSamples) {
    std::vector<ScheduledEvent> out;

    // Flush any pending note-offs (stop / jump / new generation) first.
    out.insert(out.end(), pendingOffs_.begin(), pendingOffs_.end());
    pendingOffs_.clear();

    if (!isPlaying) {
        if (wasPlaying_) {
            killActiveNotes(out, 0);
            wasPlaying_ = false;
        }
        lastPpq_ = ppqPosition;
        return out;
    }

    // Transport jumped (seek / restart): kill everything, resync.
    if (lastPpq_ >= 0.0 && ppqPosition < lastPpq_ - 0.001) {
        killActiveNotes(out, 0);
    }
    wasPlaying_ = true;

    if (!generation_ || numSamples <= 0 || sampleRate <= 0.0) {
        lastPpq_ = ppqPosition;
        return out;
    }

    const double blockBeats = static_cast<double>(numSamples) / sampleRate
        * (bpm_ / 60.0);
    const double blockStart = ppqPosition;
    const double blockEnd = ppqPosition + blockBeats;

    // A layer that just got muted or soloed away kills its sounding
    // notes now instead of letting them ring to their end time.
    for (int layer = 0; layer < 3; ++layer) {
        const bool effective = layerEffectivelyEnabled(layer);
        if (lastEffectiveEnabled_[layer] && !effective)
            killLayerNotes(layer, out, 0);
        lastEffectiveEnabled_[layer] = effective;
    }

    // X macro -> MIDI CCs: one CC per X ASSIGN slot that is not Off
    // (defaults CC74 filter cutoff, CC71 resonance, CC11 expression).
    // Only sent when the value changes.
    const int ccValue = xMorphToCcValue(morph_);
    for (int slot = 0; slot < 3; ++slot) {
        const int cc = xAssign_.cc[slot];
        if (cc < 0)
            continue;
        if (ccValue != lastCc_[slot]) {
            out.push_back(ScheduledEvent{0, 0, 0, false, 0, 1, cc, ccValue});
            lastCc_[slot] = ccValue;
        }
    }

    const Idea& idea = generation_->ideas[static_cast<size_t>(currentIdea_)];

    if (pendingIdea_ >= 0) {
        // Next bar line at or after the block start.
        const double boundary = std::ceil(blockStart / 4.0) * 4.0;
        if (boundary < blockEnd) {
            // Split the block: old idea before the line, new idea after.
            if (boundary > blockStart)
                collectSegment(idea, blockStart, boundary, blockStart, blockBeats, numSamples, out);
            const int boundaryOffset = static_cast<int>(std::floor(
                (boundary - blockStart) / blockBeats * numSamples));
            killActiveNotes(out, std::max(0, std::min(numSamples - 1, boundaryOffset)));
            currentIdea_ = pendingIdea_;
            pendingIdea_ = -1;
            const Idea& newIdea = generation_->ideas[static_cast<size_t>(currentIdea_)];
            collectSegment(newIdea, boundary, blockEnd, blockStart, blockBeats, numSamples, out);
        } else {
            collectSegment(idea, blockStart, blockEnd, blockStart, blockBeats, numSamples, out);
        }
    } else {
        collectSegment(idea, blockStart, blockEnd, blockStart, blockBeats, numSamples, out);
    }

    // Order by time; at the same offset: CC first, then note-offs,
    // then note-ons.
    const auto rank = [](const ScheduledEvent& e) {
        if (e.ccNumber >= 0) return 0;
        if (!e.noteOn) return 1;
        return 2;
    };
    std::stable_sort(out.begin(), out.end(), [&](const ScheduledEvent& a, const ScheduledEvent& b) {
        if (a.sampleOffset != b.sampleOffset)
            return a.sampleOffset < b.sampleOffset;
        return rank(a) < rank(b);
    });

    lastPpq_ = blockEnd;
    return out;
}

} // namespace sprout
