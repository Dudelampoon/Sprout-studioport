// PluginParameters.h — parameter IDs, ranges, and defaults for Sprout.
// Shared by the processor (AudioProcessorValueTreeState layout) and the
// editor (attachments). Keep IDs stable: hosts store automation by ID.
//
// v3 (MIDI-only): the preset parameters, the six FX units, and the dB
// levels are gone. Per-layer level is now a MIDI velocity trim
// (0..127, 100 = as written), and the X/Y pad's X axis drives three
// assignable CC slots (X ASSIGN, -1 = Off; defaults CC74 / CC71 /
// CC11). No audio parameters remain anywhere in the plugin.

#pragma once

#include <juce_audio_processors/juce_audio_processors.h>

namespace sprout {

namespace Param {
    inline constexpr const char* kTag        = "tag";        // choice: 7 genre tags
    inline constexpr const char* kMood       = "mood";       // choice: None/Dark/Chill/Energetic/Happy/Sad
    inline constexpr const char* kKey        = "key";        // choice: 12 keys (C..B)
    inline constexpr const char* kScale      = "scale";      // choice: Minor/Major
    inline constexpr const char* kKeyScaleOn = "keyScaleOn"; // bool: Key & Scale active (default OFF)
    inline constexpr const char* kBars       = "bars";       // choice: 4 bars / 8 bars
    inline constexpr const char* kBpm        = "bpm";        // 60..180 (standalone clock)
    inline constexpr const char* kDensity    = "density";    // 0..100 %
    inline constexpr const char* kSwing      = "swing";      // 0..75 %
    inline constexpr const char* kTranspose  = "transpose";  // -12..+12 semitones (X/Y pad Y)
    inline constexpr const char* kMorph      = "morph";      // 0..1 (X/Y pad X)
    inline constexpr const char* kIdea       = "idea";       // 0..7 selected idea
    inline constexpr const char* kChordsOn   = "chordsOn";   // bool
    inline constexpr const char* kMelodyOn   = "melodyOn";   // bool
    inline constexpr const char* kBassOn     = "bassOn";     // bool
    inline constexpr const char* kChordsTranspose = "chordsTranspose"; // -12..+12
    inline constexpr const char* kMelodyTranspose = "melodyTranspose"; // -12..+12
    inline constexpr const char* kBassTranspose   = "bassTranspose";   // -12..+12
    // Per-layer MIDI velocity trim: 0..127, 100 = as written.
    inline constexpr const char* kChordsVelTrim = "chordsVelTrim";
    inline constexpr const char* kMelodyVelTrim = "melodyVelTrim";
    inline constexpr const char* kBassVelTrim   = "bassVelTrim";
    // Per-layer lock (v4): a locked lane's pattern is frozen — the
    // global SPROUT button regenerates only the unlocked lanes, and
    // that lane's REGEN button is disabled while locked. Browsing
    // ideas still switches all lanes; mute, solo, transpose and
    // velocity trim keep working on a locked lane. Saved with the
    // state, so a lock survives closing and reopening the plugin.
    inline constexpr const char* kChordsLock = "chordsLock";
    inline constexpr const char* kMelodyLock = "melodyLock";
    inline constexpr const char* kBassLock   = "bassLock";
    // X ASSIGN slots: CC number the X axis drives, -1 = Off.
    // Defaults: 74 (filter cutoff), 71 (resonance), 11 (expression).
    inline constexpr const char* kXSlotIds[3] = {"xSlot1", "xSlot2", "xSlot3"};
    inline constexpr int kXSlotDefaults[3] = {74, 71, 11};
    inline constexpr const char* kPlay       = "play";       // bool (legacy; preview PLAY is not saved)
    inline constexpr const char* kSoundsOn   = "soundsOn";   // bool (built-in preview sounds, default ON)
}

inline juce::AudioProcessorValueTreeState::ParameterLayout createParameterLayout() {
    std::vector<std::unique_ptr<juce::RangedAudioParameter>> params;

    params.push_back(std::make_unique<juce::AudioParameterChoice>(
        Param::kTag, "Genre tag",
        juce::StringArray{"Trap", "Melodic Rap", "90s Rap", "R&B",
                          "Alt Hip-Hop", "Dark", "Chill"}, 0));

    params.push_back(std::make_unique<juce::AudioParameterChoice>(
        Param::kMood, "Mood",
        juce::StringArray{"None", "Dark", "Chill", "Energetic", "Happy", "Sad"}, 0));

    params.push_back(std::make_unique<juce::AudioParameterChoice>(
        Param::kKey, "Key",
        juce::StringArray{"C", "C#", "D", "D#", "E", "F",
                          "F#", "G", "G#", "A", "A#", "B"}, 0));

    params.push_back(std::make_unique<juce::AudioParameterChoice>(
        Param::kScale, "Scale",
        juce::StringArray{"Minor", "Major"}, 0));

    params.push_back(std::make_unique<juce::AudioParameterBool>(
        Param::kKeyScaleOn, "Key & Scale", false));

    params.push_back(std::make_unique<juce::AudioParameterChoice>(
        Param::kBars, "Bars",
        juce::StringArray{"4 bars", "8 bars"}, 0));

    params.push_back(std::make_unique<juce::AudioParameterFloat>(
        Param::kBpm, "BPM",
        juce::NormalisableRange<float>(60.0f, 180.0f, 0.5f), 140.0f,
        juce::AudioParameterFloatAttributes().withLabel("BPM")));

    params.push_back(std::make_unique<juce::AudioParameterFloat>(
        Param::kDensity, "Density",
        juce::NormalisableRange<float>(0.0f, 100.0f, 0.5f), 60.0f,
        juce::AudioParameterFloatAttributes().withLabel("%")));

    params.push_back(std::make_unique<juce::AudioParameterFloat>(
        Param::kSwing, "Swing",
        juce::NormalisableRange<float>(0.0f, 75.0f, 0.5f), 0.0f,
        juce::AudioParameterFloatAttributes().withLabel("%")));

    params.push_back(std::make_unique<juce::AudioParameterInt>(
        Param::kTranspose, "Transpose", -12, 12, 0));

    params.push_back(std::make_unique<juce::AudioParameterFloat>(
        Param::kMorph, "Morph",
        juce::NormalisableRange<float>(0.0f, 1.0f, 0.01f), 0.0f));

    params.push_back(std::make_unique<juce::AudioParameterInt>(
        Param::kIdea, "Idea", 0, 7, 0));

    params.push_back(std::make_unique<juce::AudioParameterBool>(
        Param::kChordsOn, "Chords", true));
    params.push_back(std::make_unique<juce::AudioParameterBool>(
        Param::kMelodyOn, "Melody", true));
    params.push_back(std::make_unique<juce::AudioParameterBool>(
        Param::kBassOn, "Bass", true));

    const char* transposeParamIds[3] = {Param::kChordsTranspose, Param::kMelodyTranspose,
                                        Param::kBassTranspose};
    const char* transposeParamNames[3] = {"Chords transpose", "Melody transpose",
                                          "Bass transpose"};
    for (int layer = 0; layer < 3; ++layer)
        params.push_back(std::make_unique<juce::AudioParameterInt>(
            transposeParamIds[layer], transposeParamNames[layer], -12, 12, 0));

    const char* velTrimParamIds[3] = {Param::kChordsVelTrim, Param::kMelodyVelTrim,
                                      Param::kBassVelTrim};
    const char* velTrimParamNames[3] = {"Chords velocity trim", "Melody velocity trim",
                                        "Bass velocity trim"};
    for (int layer = 0; layer < 3; ++layer)
        params.push_back(std::make_unique<juce::AudioParameterInt>(
            velTrimParamIds[layer], velTrimParamNames[layer], 0, 127, 100));

    const char* lockParamIds[3] = {Param::kChordsLock, Param::kMelodyLock, Param::kBassLock};
    const char* lockParamNames[3] = {"Chords lock", "Melody lock", "Bass lock"};
    for (int layer = 0; layer < 3; ++layer)
        params.push_back(std::make_unique<juce::AudioParameterBool>(
            lockParamIds[layer], lockParamNames[layer], false));

    for (int slot = 0; slot < 3; ++slot)
        params.push_back(std::make_unique<juce::AudioParameterInt>(
            Param::kXSlotIds[slot],
            juce::String("X assign slot ") + juce::String(slot + 1),
            -1, 127, Param::kXSlotDefaults[slot]));

    params.push_back(std::make_unique<juce::AudioParameterBool>(
        Param::kPlay, "Play", false));
    // StudioPort variant: built-in preview sounds. OFF = silent audio,
    // MIDI output unchanged (MIDI out is the primary purpose).
    params.push_back(std::make_unique<juce::AudioParameterBool>(
        Param::kSoundsOn, "Built-in sounds", true));

    return {params.begin(), params.end()};
}

} // namespace sprout
