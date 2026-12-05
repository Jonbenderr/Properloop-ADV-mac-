# ProperLoop ADV — loop compositing sampler (VST3 / Standalone)

by Jon Bender

Eight loop slots, a 32-step sequencer that chops between them, a per-step effects matrix,
pitch-preserving time-stretch, lots of randomisation, and drag-out of the result as audio.

![ProperLoop ADV UI](docs/properloop_ui.png)

---

## Install (prebuilt Windows build)

1. Copy the whole **`ProperLoop ADV.vst3`** folder to `C:\Program Files\Common Files\VST3\`
2. In Ableton Live: *Options → Preferences → Plug-Ins* → turn on **Use VST3 Plug-In System Folders** → **Rescan**.
3. It's an **instrument**: drop it on a MIDI track. It follows Live's transport — press play.

`ProperLoop ADV.exe` is a standalone version (press **RUN** to start its internal clock).

> The prebuilt binaries were cross-compiled (MinGW + JUCE 7) and have **not yet been tested on a real
> Windows machine**. If anything misbehaves, build from source with Visual Studio (below) — that is the
> reference build.

## Build from source (Windows)

Requirements: **Visual Studio 2022 or newer** (workload "Desktop development with C++"), **CMake 3.22+**, **Git**.

```bat
cmake -B build -A x64
cmake --build build --config Release --target ProperLoop_VST3 ProperLoop_Standalone
```

JUCE 8 and Signalsmith Stretch are downloaded automatically. Output:
`build\ProperLoop_artefacts\Release\VST3\ProperLoop ADV.vst3` and `...\Standalone\ProperLoop ADV.exe`.

## Mac (Apple Silicon and Intel)

On macOS you get three versions: **VST3**, **Audio Unit (AU)** and a **Standalone** app — one universal build runs
natively on both Apple Silicon (M1–M4…) and Intel Macs, macOS 10.15 or newer. Ableton Live on Mac can use the
VST3 or the AU (they're the same plugin; pick one).

### Option A — build it on a Mac (about 10 minutes the first time)
1. Install **Xcode** from the App Store (open it once so it finishes installing its components).
2. Install **CMake**: download it from cmake.org, or with Homebrew: `brew install cmake`.
3. In Terminal, inside this folder:
   ```bash
   cmake -B build -G Xcode
   cmake --build build --config Release --target ProperLoop_VST3 ProperLoop_AU ProperLoop_Standalone
   ```
4. Copy the results from `build/ProperLoop_artefacts/Release/`:
   - `VST3/ProperLoop ADV.vst3` → `~/Library/Audio/Plug-Ins/VST3/`
   - `AU/ProperLoop ADV.component` → `~/Library/Audio/Plug-Ins/Components/`
   - `Standalone/ProperLoop ADV.app` → `Applications` (optional)
5. In Live: *Settings → Plug-Ins* → turn on **Use Audio Units v2** and/or **Use VST3 Plug-In Custom Folder /
   System Folders** → **Rescan**.

### Option B — let GitHub build it (no Mac tools needed)
Push this folder to a GitHub repository. `.github/workflows/build.yml` builds the **Windows and Mac** versions on
GitHub's servers. Open the **Actions** tab → latest run → download **ProperLoop-ADV-Mac** under *Artifacts*.

**Downloaded builds and macOS security:** a plugin built on another computer isn't signed with an Apple Developer ID,
so macOS will block it ("can't be opened" / "damaged"). After copying it into place, run once in Terminal:
```bash
xattr -dr com.apple.quarantine ~/Library/Audio/Plug-Ins/VST3/"ProperLoop ADV.vst3"
xattr -dr com.apple.quarantine ~/Library/Audio/Plug-Ins/Components/"ProperLoop ADV.component"
```
Builds you make yourself on your own Mac (Option A) don't need this. To give the plugin to other people without
that step, it has to be signed and notarized with an Apple Developer account ($99/year).

---

## How it works

### Loop slots (top row)
- **Drop** audio files onto a slot (WAV, AIFF, FLAC, OGG, MP3) or **click the waveform** to browse.
  Dropping several files fills consecutive slots.
- **Beats: Auto** reads the tempo from the file name (`MyBreak_136bpm.wav`, `loop 92 bpm.wav`). If none is
  found it guesses a power-of-two length (1–64 beats) with a sensible tempo. Override it with the menu.
- **Stretch** keeps pitch and follows the host tempo (Signalsmith Stretch, rendered in the background so it's
  CPU-free during playback — you'll briefly see *stretching…* after a tempo change while the previous render
  keeps playing in sync). **Repitch** is turntable-style varispeed.
- **Pitch** (±24 semitones, Stretch mode only), **Vol**, **Pan** per slot.
- **▶ Audition** (in the slot header) plays that loop on its own, looped and locked to the beat, so you can check
  timing and pitch. While Live is playing it follows Live's position (the sequencer goes quiet); when stopped it
  runs from its own clock. **CLICK** (under RUN) adds a metronome — higher click on the "1". Click ▶ again to stop.
  A white line on the waveform shows where the audition, or the sequencer, is reading.

### Loop generator
Every slot has a **GEN** button. It opens a small panel:
- **Style** — Techno, IDM, Jungle, Breakbeat, Electro
- **Type** — Drums, Bass, Chords, Percussion
- **Length** — 1, 2 or 4 bars · **Key** and **Scale** (Minor, Dorian, Phrygian, Major) for bass and chords
- **GENERATE** makes a new loop in that slot at the current tempo — every press is different. Keep pressing until
  you like one. **Shift+click GEN** regenerates instantly with the last settings, without opening the panel.

Loops are synthesized (drum-machine and synth sounds, no samples), loop seamlessly, and are level-matched.
Generated loops are saved in your Live set as a tiny recipe and rebuilt exactly the same when the set opens —
no audio files needed. Generate bass and chords with the same Key/Scale so they fit together.

### Sequencer
- **Slot grid** — which loop plays on each step. Click/drag to paint, click again for a rest.
  Each lit cell shows the waveform of exactly what that step plays (slice + offset, reverse, ratchets, gate,
  velocity, and Speed-mode pitch).
- **Slices are locked to steps**: step 1 plays slice 1, step 2 plays slice 2, and so on (a slice = one step
  long). When the pattern restarts, the loop restarts with it — even if the loop is longer than the pattern.
- **SEQ** (next to "SEQUENCER") turns the sequencer on/off. Off = the pattern doesn't run with the transport, so
  you can play steps by hand from MIDI (see below) and use ProperLoop as a drum machine / chop mixer.
- **POLY** (next to "SEQUENCER") lets a step play several loops at once: click more cells in the same column to
  stack them. All stacked loops share that step's slice, pitch, reverse, ratchet, gate, velocity and FX.
  With POLY off, each step plays one loop; any stacked loops are kept and shown as faint outlines, so turning
  POLY back on brings them back. The slot dice and RND ALL stack 1–2 extra loops on some steps when POLY is on.
  A white outline shows what's *actually* playing right now (after probability and chaos).
- **Slice offset** — shifts which slice a step plays: 0 = its own slice, -1 = the previous one (a repeat),
  +4 = one beat ahead (at 1/16), etc. Range ±16; bars grow up/down from the centre line.
- **Pitch** — per-step transpose, ±12 semitones (bars up/down from the centre line). **STEP PITCH** in the
  header picks how it behaves:
  - **Keep time** (default): the slice keeps its length, only the pitch moves — like a pitch-shifted chop that stays
    on the grid. Each pitch you use is pre-rendered in the background (a few hundred ms); until it's ready that step
    plays in Speed style.
  - **Speed**: classic sampler/turntable — +12 plays the slice at double speed, -12 at half speed.
  Step pitch adds to the slot's own Pitch knob.
  The **scale menu** on the Pitch lane locks it to a scale: Chromatic (off), Major, Minor, Dorian, Phrygian,
  Lydian, Mixolydian, Harmonic Minor, Major/Minor Pentatonic, Blues. 0 = the loop's own key. Drawn values snap
  to the scale, and anything the dice, Mutate or MIDI pads produce plays in the scale too. Changing the scale
  re-fits the whole lane instantly (your drawn values are kept). The scale is stored with scenes.
- **Reverse**, **Ratchet** (x2–x4 retriggers), **Probability**, **Gate** (step length), **Velocity**.
- Drag across steps to draw values. **Double-click** a step to reset it.
- **STEP** sets the division (1/4–1/32), **LENGTH** 1–32 steps, **SWING** shuffles off-beats.
- Everything is sample-accurately locked to the host's song position, so it never drifts.

### FX matrix
Six effects — **Filter, Drive, Crush, Ring, Delay, Reverb** — each switchable per step. **ALL** latches
an effect on for every step. Delay and reverb are sends, so their tails ring on after the step ends.
Switching is smoothed (no clicks).

### Randomisation
- **Dice** next to each lane / FX row randomises just that lane.
- **RND ALL** and the dice create new values. **CLEAR** resets the pattern.
- **SHUFFLE**, **ROT** left/right, **REVERSE** and **MUTATE** only *rearrange* the steps you already have.
  SHUFFLE moves whole steps (all lanes together).
- **MUTATE scrambles every lane on its own**: the ratchets get shuffled among the steps, the pitches separately,
  the gates separately, each FX row separately, and so on — so a ratchet can end up on any step, under a different
  loop and pitch. *Amount* sets how scrambled (low = a few values move, 100% = every lane fully shuffled). Loops
  move together with their audio chunk, and rests move too.
  Steps move exactly as they are — every lane keeps its values. A moved step still plays the slice from its
  old spot (plus its offset), so the chops really move.
- **RND FX** randomises effect settings; **RND PITCH** randomises slot pitches.
- **CHAOS** — a live, non-destructive shuffle: each step has this chance of being swapped for another step of your
  pattern as it plays (nothing new is invented, and the pattern isn't changed).
- **AUTO-MUTATE** — runs MUTATE every 1/2/4/8 bars, by *Amount* (this does change the pattern; UNDO works).
- **UNDO** steps back through the last 50 pattern changes.

### INIT
**INIT** (bottom left) resets everything to the initial state: every knob/menu to its default, the pattern back to
straight playback of loop 1, the FX matrix off, and scenes cleared — loops stay loaded. **Shift+click INIT** also
unloads all loops. It asks for confirmation, and the pattern part can be undone with UNDO.

### Scenes
Eight memories. Each one stores the **pattern plus STEP, LENGTH, SWING and the Auto-Mutate settings** (rate and Amount).
**Shift+click** stores, **click** recalls (an empty scene stores on first click). MIDI C1–G1 recall scenes 1–8,
so you can jump between e.g. a steady scene (Auto-Mutate off) and a wild one (every bar, high Amount).

### MIDI control (play notes into the track)
| Note (Live naming) | Action |
|---|---|
| **C2 – G4 (48–79)** | **Play step 1–32 by hand** (C2 = step 1, C#2 = step 2, …) |
| C1 – G1 (36–43) | Recall scene 1–8 |
| C0 (24) | Mutate (scramble each lane) |
| C#0 (25) | Randomise all |
| D0 (26) | Shuffle |
| D#0 (27) | Randomise FX matrix |
| E0 (28) | Rotate right |
| F0 (29) | Randomise pitch sequence |

**Step pads:** a note plays that step like a drum hit — its loop(s) (all stacked loops in POLY), slice + offset,
pitch, reverse, ratchet and gate, for one step's length. Note velocity scales the step's velocity. The step's
FX switch on with the hit. Hitting the same pad again cuts the previous hit; different pads overlap freely.
Pads work with SEQ on or off, and with the transport stopped. Hits flash in the grid.

### Drag loop out
Drag the **DRAG LOOP** pad into an Ableton audio track (or the browser/desktop) to drop the current
sequence as a WAV at the current tempo — FX included, with tails pre-rolled so it loops seamlessly.
- The menu on the pad sets the length: **Pattern** (one pass) or **1 – 64 bars**. It's saved with your set.
- The render plays out like a live performance: probability and chaos roll fresh each pass, and if
  **Auto-Mutate** is on, the pattern keeps evolving through the file (every 1/2/4/8 bars, by Amount).
  The pad shows "with auto-mutate" when that's active. Your actual pattern is not changed by rendering.
- Click the pad instead to save the file somewhere.

---

## Notes
- Loops are referenced by file path in your Live set (not embedded), max 120 s per file.
- Tests: `cmake -B build -DPROPERLOOP_BUILD_TESTS=ON` builds `EngineTest` (headless: tempo detection,
  stretch accuracy, sync, declicking, randomiser validity) and `UiSnapshot`.
- **Licences:** JUCE is dual-licensed (AGPLv3 or commercial) — check JUCE's current licence terms before
  selling a closed-source build. Signalsmith Stretch and Signalsmith Linear are MIT.

### Source map
| File | What |
|---|---|
| `Source/Engine.*` | Sequencer, voices with crossfades, FX chain |
| `Source/SlotBank.*` | File loading, tempo detection, background time-stretch rendering |
| `Source/Randomizer.*` | All pattern randomisers (lock-free, audio-thread safe) |
| `Source/Pattern.h` | Step data (atomics), scenes, save/load |
| `Source/Params.h` | All automatable parameters |
| `Source/PluginProcessor.*` | Host sync, MIDI, state, drag-out render |
| `Source/PluginEditor.*` | UI |
