# Sprout for StudioPort — step by step

Sprout (the Spawn-style generator we made) rebuilt as a Mac VST3 for
**Dubspot StudioPort** on your iPad. **MIDI out is the point**: chords
on channel 1, melody on 2, bass on 3, plus the X/Y pad CCs. It also has
simple built-in sounds so you can hear ideas anywhere — **SOUNDS OFF**
silences those in one tap and the MIDI keeps flowing exactly the same.

Honest status: the plugin side is standard VST3 and tested on Linux,
but **nobody has run it in StudioPort yet**. And per Bryce/Dubspot,
**StudioPort has no MIDI out yet — it's coming**. Sprout is already fully
wired and tested for it, so the day StudioPort adds MIDI out, Sprout
should just work with your keyboard sounds, no rebuild needed. Today:
hear it with the built-in sounds, and use the MIDI file export (Step 5)
to get notes to your keyboard sounds. The original native Sprout AUv3
remains the live-MIDI route meanwhile.

You get **two** VST3s, identical MIDI, different classification:
- **Sprout.vst3** — instrument. Test this first.
- **Sprout MIDI.vst3** — effect (Fx). Test this if the instrument's MIDI
  doesn't route; some hosts only forward MIDI from one or the other.

## Step 1 — Put the project on GitHub (public repo)

1. Unzip `sprout-studioport-vst3-project.zip` in Files.
2. On github.com: **+ → New repository**, name it `sprout-studioport`,
   **Public** (free macOS builds need public), tick **Add a README**,
   **Create repository**.
3. **Add file → Upload files**. Upload the *contents* of the folder:
   `CMakeLists.txt`, `README.md`, `STEP-BY-STEP.md`, `Source`, `Tests`.
   Commit.
4. **The hidden-folder trap:** iPad Files hides `.github`, so add the
   workflow by hand: **Add file → Create new file**, type the filename
   exactly `.github/workflows/build.yml` (GitHub makes the folders as
   you type the slashes), then paste in everything from
   `sprout-studioport-workflow.yml` (open it in Files, Select All, Copy).
   **Commit changes**.
   - On the MacBook instead: Finder **Cmd + Shift + .** shows `.github`,
     and you can drag everything in one go and skip step 4.

## Step 2 — Let GitHub build it

1. Repo → **Actions** tab. A run called **"Build Sprout StudioPort VST3
   (Mac)"** starts by itself. If it doesn't, tap the workflow name on the
   left → **Run workflow**.
2. Wait for the green check (roughly 10–20 minutes — it builds two
   Universal VST3s). Red X: tap the run, copy the error text, send it to
   Meta.
3. The build checks itself: arm64 slice present, and none of the 9
   symbols that blocked Spawn. If those steps pass, the file is as
   StudioPort-friendly as we can make it from here.
4. Tap the finished run → **Artifacts** → download
   **Sprout-StudioPort-VST3** (within 30 days). Unzip GitHub's outer zip
   once — inside is `Sprout-StudioPort-VST3.zip`. **Don't unzip that
   inner one**; StudioPort opens ZIPs itself.

## Step 3 — Import into StudioPort

1. StudioPort → **Add Device → Choose Device Bundle** → pick
   `Sprout-StudioPort-VST3.zip`.
2. Import **Sprout** first. If it only offers one, or you want both,
   repeat and import **Sprout MIDI** too. No license, no activation, no
   sample content — there is nothing else to install.
3. Set StudioPort's buffer to the maximum (1024+).
4. Load Sprout standalone, tap **PLAY**. You should hear chords, melody
   and bass on its own clock (BPM slider is in the tag dropdown), hit
   **SPROUT** for new ideas, tap **SOUNDS OFF** to check it goes silent.
   If it fails to load, tap **Copy** on the error and send Meta the log —
   same as the Spawn log, that tells us exactly what's missing.

## Step 4 — MIDI routing test (later, when StudioPort adds MIDI out)

Skip this for now — StudioPort can't pass live MIDI yet. In Cubasis today
just check Sprout loads via StudioPort Synth, follows the tempo, and the
built-in sounds play. When Dubspot ships MIDI out, run this:

**Cubasis, instrument first:**
1. New MIDI track → instrument → **StudioPort Synth** (Pro) → load
   **Sprout** inside it. Press Cubasis play: Sprout should follow the
   Cubasis tempo/transport (host play overrides its PLAY button) and you
   should hear the built-in sounds.
2. Now look for MIDI leaving it: check the StudioPort AU window and
   Cubasis track options for anything like **MIDI output**, **Rec to
   track**, or a MIDI source/routing choice on another track. If another
   track can pick StudioPort/Sprout as its MIDI input, put one of your
   keyboard sounds there, tap **SOUNDS OFF** in Sprout, and press play.
3. If Cubasis offers **Rec to track** for the StudioPort window, try
   recording a few bars and see if notes land in the timeline.

**If that doesn't route, effect version:**
4. Put **StudioPort FX** with **Sprout MIDI** on a track and repeat the
   search for MIDI output / Rec to track / MIDI source options.

**AUM (if you have it):** AUM is the best MIDI-routing test on iPad.
Load StudioPort Synth (Sprout) in one channel, your keyboard app in
another, open AUM's MIDI routing matrix, and see if the StudioPort
channel appears as a MIDI source you can route into the keyboard.
Repeat with StudioPort FX + Sprout MIDI if the synth doesn't appear.

**Channels:** chords 1, melody 2, bass 3 — if your keyboard app lets you
pick a MIDI channel, that's how you split the lanes across sounds.
Mute/solo in Sprout also works: muted lanes send no MIDI.

## Step 5 — Guaranteed fallback: MIDI file

**MIDI** button → **Bundle** (one .mid, three tracks/channels) or
**Split** (three files). It uses JUCE's own file browser, not a native
Mac dialog, but where StudioPort's emulated filesystem actually lands is
untested — if the file vanishes or the browser misbehaves, tell Meta.
Drag-out from the pattern handle is also still in the code but untested
inside StudioPort. Import the .mid into Cubasis and put any keyboard
sound on it.

## What to report back

1. Did Sprout load in StudioPort? (If not: the copied error log.)
2. Standalone PLAY: sound? SOUNDS OFF silent?
3. Cubasis: follows tempo? Any MIDI output / Rec to track option, for
   Synth or FX?
4. AUM (if tried): does StudioPort appear as a MIDI source?
5. MIDI export: did a usable .mid appear, and where?

Live MIDI won't forward yet — StudioPort hasn't shipped it. Sprout is
ready for it; until then the file export gets ideas into your keyboard
sounds, and the original native Sprout AUv3 is the proper live-MIDI route.
