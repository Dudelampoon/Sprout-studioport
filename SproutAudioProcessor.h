// SproutAudioProcessor.h — JUCE wrapper around the Sprout engine,
// StudioPort VST3 variant (forked from Sprout v7 AUv3; the original
// project is untouched).
//
// MIDI OUT IS THE PRIMARY PURPOSE: the generated notes and X ASSIGN CCs
// leave on a proper VST3 MIDI output event bus (NEEDS_MIDI_OUTPUT;
// JUCE exposes one 16-channel "MIDI Output" event bus), chords ch 1,
// melody ch 2, bass ch 3, exactly as v7. Whether Dubspot StudioPort
// forwards that bus to Cubasis/AUM is StudioPort's layer and is
// UNVERIFIED — the plugin side is standard VST3.
//
// Two builds share this code: "Sprout" (instrument) and, with
// SPROUT_FX_VARIANT=1, "Sprout MIDI" (Fx effect with stereo in/out),
// because which classification StudioPort/hosts route MIDI from is
// unknown. Both emit identical MIDI.
//
// Built-in sounds are a preview bonus only (BuiltinSynth, no samples):
// SOUNDS ON/OFF silences the audio in one tap while MIDI keeps flowing
// byte-identically (tested). Incoming host MIDI plays the melody sound
// and is NOT re-emitted.
//
// Transport: if the host playhead is playing and gives a ppq position,
// Sprout follows host ppq/BPM. Otherwise the PLAY button runs an
// internal preview clock at the BPM slider (StudioPort standalone may
// give no useful transport). Host play always overrides the preview.

#pragma once

#ifndef SPROUT_FX_VARIANT
#define SPROUT_FX_VARIANT 0
#endif

#include <array>
#include <atomic>
#include <functional>
#include <memory>
#include <mutex>
#include <random>
#include <string>

#include <juce_audio_processors/juce_audio_processors.h>

#include "../Engine/BuiltinSynth.h"
#include "../Engine/CcAssign.h"
#include "../Engine/IdeaGenerator.h"
#include "../Engine/PatternPlayer.h"
#include "PluginParameters.h"

class SproutAudioProcessor : public juce::AudioProcessor {
public:
    SproutAudioProcessor();
    ~SproutAudioProcessor() override;

    // --- AudioProcessor overrides ---
    const juce::String getName() const override {
#if SPROUT_FX_VARIANT
        return "Sprout MIDI";
#else
        return "Sprout";
#endif
    }
    bool acceptsMidi() const override { return true; }
    bool producesMidi() const override { return true; }
    bool isMidiEffect() const override { return false; } // instrument / Fx, never a MIDI-effect type
    double getTailLengthSeconds() const override { return 1.0; }
    int getNumPrograms() override { return 1; }
    int getCurrentProgram() override { return 0; }
    void setCurrentProgram(int) override {}
    const juce::String getProgramName(int) override { return {}; }
    void changeProgramName(int, const juce::String&) override {}

    void prepareToPlay(double sampleRate, int samplesPerBlock) override;
    void releaseResources() override;
    bool isBusesLayoutSupported(const BusesLayout& layouts) const override;
    void processBlock(juce::AudioBuffer<float>& buffer, juce::MidiBuffer& midiMessages) override;

    bool hasEditor() const override { return true; }
    juce::AudioProcessorEditor* createEditor() override;

    void getStateInformation(juce::MemoryBlock& destData) override;
    void setStateInformation(const void* data, int sizeInBytes) override;

    // --- Used by the editor ---
    juce::AudioProcessorValueTreeState& getAPVTS() { return apvts_; }
    bool isStandalone() const { return juce::PluginHostType::getPluginLoadedAs() == wrapperType_Standalone; }

    // Generate 8 fresh ideas (new random seed). Runs on the message
    // thread; the audio thread picks the new generation up next block.
    // Locked lanes survive: their patterns are carried over from the
    // previous generation (see applyLayerLocks), and the generation
    // keeps the previous key/scale so locked notes stay in key.
    void generateNewIdeas();
    // v7 — re-key: regenerate the current 8 ideas in a new key/scale
    // using the SAME base seed, so the ideas keep their shape and
    // their names — only the pitches move. Picking a key turns Key &
    // Scale ON (picking implies wanting that key); the selected idea
    // stays selected. Locked lanes stay frozen exactly as they are
    // (copied from the previous generation, old key and all) — unlock
    // a lane to re-key it. If the current mood forces a different
    // scale than the one picked (Happy forces major, Sad/Dark force
    // minor), the mood is reset to None so the picked scale wins.
    // regenerateRandomKey() turns Key & Scale OFF again (random key
    // per generation, derived from the seed) and regenerates the
    // same way.
    void regenerateInKey(int rootPc, int scale);
    void regenerateRandomKey();
    // Re-roll one layer of the current idea (0 chords, 1 melody, 2 bass).
    // A locked lane is a no-op — its REGEN button is disabled while locked.
    void regenerateLayer(int layer);

    // Lane locks (v4): per-lane, independent. Lock state is a
    // parameter, so it is saved with the project and restored on load.
    bool isLayerLocked(int layer) const;
    void setLayerLocked(int layer, bool locked);
    std::array<bool, 3> getLayerLocks() const;

    // The generation the editor should draw (may be one block ahead of
    // what the audio thread is playing).
    std::shared_ptr<const sprout::Generation> getGeneration() const;

    // Transport / playhead state for the editor (atomics, safe to read
    // on the message thread).
    double getLoopPositionBeats() const { return lastLoopPos_.load(); }
    // The SELECTED idea, from the parameter — not the audio thread's
    // mirror. The mirror only updates when audio runs (processBlock),
    // so the editor's < > buttons and REGEN computed from it would use
    // a stale idea whenever the transport is stopped (v4 bug: < and >
    // kept computing from idea 0). The parameter is an atomic read,
    // so this is safe on any thread.
    int getCurrentIdea() const;
    int getCurrentBar() const { return currentBarMirror_.load(); }
    bool isPlaying() const { return lastIsPlaying_.load(); }
    double getHostBpm() const { return lastBpm_.load(); }
    juce::String getStatusText() const;
    juce::String getCurrentIdeaName() const;

    // Internal preview transport (PLAY button). Host play overrides it.
    // Not saved in state, so a reopened project never starts by itself.
    void setStandalonePlaying(bool playing) { standalonePlaying_.store(playing); }
    bool isStandalonePlaying() const { return standalonePlaying_.load(); }

    // Write the current idea to a MIDI file (Bundle:
    // one file, three tracks) or three files (Split: one per layer).
    bool exportCurrentIdeaMidi(const juce::File& file) const;
    bool exportCurrentIdeaMidiSplit(const juce::File& stemFile) const;

    // Drag-and-drop (v5): write the current idea to a temp .mid for
    // dragging out of the plugin — Bundle (layer -1) or one lane
    // (0 chords, 1 melody, 2 bass). Returns the file, or an empty
    // File on failure. The caller owns the file's lifetime: delete it
    // when the drag ends (drop or cancel) — see
    // sprout::deleteDragMidiFile. Read-only: it never touches the
    // player, so starting a drag mid-playback cannot disturb the live
    // MIDI stream (Tests/test_drag.cpp proves the stream is identical
    // with and without a drag in the middle).
    //
    // v6 — drag what you hear: a Bundle drag carries ONLY the audible
    // lanes (getAudibleLayers): if any lane is soloed, only the
    // soloed lanes; otherwise all lanes whose power (On) parameter is
    // on. Muting melody + bass and dragging the pill drags chords
    // only. If NO lane is audible, no file is written, no drag
    // starts, and the status text shows "All lanes muted — nothing
    // to drag" until something is audible again or a drag succeeds.
    // A per-lane drag is unchanged: it always drags that lane, even
    // if it is muted (an explicit "give me this lane" gesture). The
    // MIDI export button is unchanged too — it always exports the
    // full idea regardless of mute/solo.
    juce::File prepareDragMidiFile(int layer) const;

    // Audible lanes for a Bundle drag (v6): solo wins, else not-muted.
    // All-false when nothing is audible.
    std::array<bool, 3> getAudibleLayers() const;

    // --- Piano-roll edits ---
    // Each copies the current generation, applies the edit, and
    // publishes it through the pending-generation handoff, so the edit
    // plays live and is what gets exported. Returns false if rejected.
    bool applyNoteEdit(int ideaIndex, int layer, int noteIndex, const sprout::Note& newNote);
    bool addNoteToIdea(int ideaIndex, int layer, const sprout::Note& note);
    bool deleteNoteFromIdea(int ideaIndex, int layer, int noteIndex);
    // 4/8-bar toggle: stretches (repeats bars 1-4 into 5-8) or
    // truncates the current generation and updates the bars parameter.
    void setBarsAndReshape(int bars);

    // Solo: -1 = no solo, 0..2 = solo that layer (editor state, not a
    // parameter — not automated or saved).
    void setSoloLayer(int layer) { soloLayer_.store(layer); }
    int getSoloLayer() const { return soloLayer_.load(); }

    // X ASSIGN settings as the editor currently has them (parameters).
    sprout::XAssign getXAssign() const;

private:
    sprout::GenerationSettings settingsFromParams() const;
    void applyPendingGeneration(); // audio thread: swap in a new generation
    void setParamValue(const char* paramId, float value);
    // Copy-on-write edit of the current generation (pending if one
    // exists, else the live one). `fn` mutates the copy; it is then
    // published as the pending generation.
    void mutateGeneration(const std::function<void(sprout::Generation&)>& fn);

    juce::AudioProcessorValueTreeState apvts_;
    sprout::PatternPlayer player_;
    sprout::BuiltinSynth synth_;

    // v7 — re-key: regenerate the current 8 ideas from the SAME base
    // seed (so the ideas keep their shape and names, only the pitches
    // move), using the current parameters. Locked lanes are copied
    // from the previous generation, frozen exactly as they are.
    // The selected idea is NOT reset (unlike generateNewIdeas, which
    // is a fresh pass and restarts on idea 0).
    void regenerateWithSameSeed();

    // Generation handoff: the editor builds generations on the message
    // thread; the audio thread swaps them in via applyPendingGeneration.
    mutable std::mutex generationMutex_;
    std::shared_ptr<const sprout::Generation> generation_;
    std::shared_ptr<const sprout::Generation> pendingGeneration_;
    std::uint32_t lastBaseSeed_ = 1;

    // Standalone internal transport (audio thread only, except the
    // atomic play flag set from the editor).
    std::atomic<bool> standalonePlaying_{false};
    double internalPpq_ = 0.0;

    // Editor-only state.
    std::atomic<int> soloLayer_{-1};

    // v6: set when a Bundle drag was refused because no lane is
    // audible. getStatusText() shows the "All lanes muted" hint while
    // it is set and nothing is audible; it self-clears when something
    // becomes audible again, and any successful drag write clears it.
    mutable std::atomic<bool> dragRefusedHint_{false};

    // Mirrors for the editor (written on the audio thread).
    std::atomic<double> lastLoopPos_{0.0};
    std::atomic<int> currentBarMirror_{0};
    std::atomic<bool> lastIsPlaying_{false};
    std::atomic<double> lastBpm_{140.0};

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR(SproutAudioProcessor)
};
