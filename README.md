# Sprout — StudioPort VST3 variant

Fork of Sprout v7 (the personal Spawn-style MIDI idea generator AUv3 at
`~/workspace/sprout-auv3`, untouched) rebuilt as Apple Silicon Mac VST3s
for Dubspot StudioPort 1.0.1 on iPad. Personal use only.

**MIDI out is the primary purpose.** Generated chords (channel 1),
melody (2), bass (3) and the X ASSIGN CCs leave on a standard VST3 MIDI
output event bus: `NEEDS_MIDI_OUTPUT TRUE` makes JUCE expose one
16-channel "MIDI Output" event bus, default-active (verified in JUCE
9.0.5 `juce_audio_plugin_client_VST3.cpp`, getBusCount/getBusInfo).
Notes/CCs, mute/solo/lock, drag-what-you-hear and export are v7 code,
unchanged. Per Bryce/Dubspot (Dec 13, 2026) **StudioPort has no MIDI out
yet, but it's coming** — Sprout stays fully wired and tested so it is
ready that day, with two classifications in case hosts route one and not
the other. Today the built-in sounds are how he hears it and MIDI file
export is how notes reach his keyboard sounds; the original native AUv3
remains the live-MIDI route meanwhile.

## Two builds, one codebase
- **Sprout.vst3** — instrument (`IS_SYNTH`, VST3 Instrument Synth,
  stereo out, code `Sprt`, `com.dudelampoon.sprout.studioport`)
- **Sprout MIDI.vst3** — Fx effect (stereo in/out, input not passed
  through, code `SprM`, `...studioport.midi`, `SPROUT_FX_VARIANT=1`)

Identical MIDI. Test instrument first, Fx second (see STEP-BY-STEP.md).

## What changed from v7
- **Built-in preview sounds** (`Source/Engine/BuiltinSynth.*`, plain
  C++): soft pad chords, pluck/keys melody, sine sub bass; 32 fixed
  voices, lookup-table oscillators, one shared low-pass swept by the
  X/Y X axis, velocity/mute/solo respected, incoming host MIDI plays
  the melody sound. No samples/content/network/activation.
- **SOUNDS ON/OFF** toggle (default ON, saved): OFF = silent audio,
  MIDI stream byte-identical (tested).
- **Transport**: host playing with a ppq position wins (tempo/transport
  followed); otherwise the always-visible PLAY button runs an internal
  clock at the BPM slider (StudioPort standalone may give no/stopped
  transport). PLAY is not saved, so projects never start by themselves.
- **Export**: MIDI button always offers Bundle/Split, using JUCE's own
  file browser (`useOSNativeDialogBox=false`) instead of a native macOS
  dialog. Emulated-filesystem landing spot unverified. Drag-out code
  retained, unverified in StudioPort.
- Tutorial §7/§8 rewritten for MIDI-out/StudioPort reality.
- iOS `MidiDragIOS.mm` not compiled (v7 added it for any APPLE platform).

## StudioPort hardening
Universal arm64+x86_64, macOS 11.0, JUCE plugin hosting explicitly OFF
(AU/VST3/VST/LV2/LADSPA/ARA — Spawn died on AUGenericView,
MusicDeviceMIDIEvent/SysEx and legacy Resource Manager symbols from its
internal AU hosting), `JUCE_WEB_BROWSER=0`, `JUCE_USE_CURL=0`, no OpenGL
module linked, ad-hoc codesign in CI. CI fails if any of those 9 symbols
appear in either Mac binary, and prints architectures/linked libraries.

## Build / test
Mac: GitHub Actions (`.github/workflows/build.yml`, macos-26/Xcode 26.6,
same as the AUv3 workflow) → `Sprout-StudioPort-VST3.zip`, both .vst3 at
top level. No Mac or GitHub auth on the build VM, so the first macOS
compile and the StudioPort import are Bryce's test — **not
StudioPort-verified**.

Linux: full VST3s compile; `Tests/` suite = v7 suites (editor MIDI-dialog
checks adapted to the popup export) + `test_studioport.cpp` (synth,
channels/CCs, mute/solo, SOUNDS OFF identical MIDI, transport fallbacks,
incoming MIDI, hardening macros).

Known unverified: macOS compile, StudioPort load/UI/touch, live MIDI
forwarding in Cubasis/AUM, host transport through StudioPort, export
browser/filesystem, drag-out, CPU under emulation.
