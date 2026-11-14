# Drum Lab

A drum-bus processor for Akai MPC standalone hardware, by dBerg Beats: Dust, Lo-Fi,
Saturation, Compression and a six-band EQ in a reorderable chain, followed by a Stereo
section, auto gain matching and master controls. The plan and status are in
[`plans/drum-lab-feasibility.md`](../../plans/drum-lab-feasibility.md); the permanent parameter
list is [`plans/drum-lab-params.md`](../../plans/drum-lab-params.md).

**Current state: Milestone 2b, core DSP with the first hardware fixes.** Saturation, Compression and the six-band EQ work and
are tested numerically. Dust and Lo-Fi are empty slots in the chain until Milestone 3. The screen
is a working test UI; the designed UI (module panels, EQ graph, analyzer) is Milestone 5.

Requirements: MPC OS 3.10.1 or later, with **Preferences → Enhancements (Beta) → Enable
Enhancements** and **External Plugin Support** both switched on.

## What works

| Part | Status |
|---|---|
| Master | Output, Input, Mix, Bypass, all click-free. Latency is a constant 15 samples (0.34 ms), reported to the MPC; the dry path is delayed to match, so Mix and Bypass never comb-filter |
| Chain order | Any order of the 5 modules, saved as the `Chain Order` parameter (in presets and projects). Swap buttons or the Chain Order knob change it. Switching order during playback is not crossfaded yet (Milestone 4) |
| Saturation | Stages A and B, 6 curves each with their own voicing (Tape, Console, Sampler, Tube, Transistor, Clip), Drive, Tone, Trim, per-stage on and mix, Serial or Parallel with A/B Balance, Amount macro, module mix, 2× oversampling (switchable) |
| Compression | Glue / Punch / Smash with different detectors and release behaviour, Clean / Analog, threshold, ratio, attack, release, auto release, knee, makeup, auto makeup, sidechain HPF, stereo link, mix, Amount macro, live GR meter |
| EQ | HP (12/24/48 dB/oct), Low (shelf/bell), Low Mid, High Mid, High (shelf/bell), LP (12/24/48), each band on/off, EQ Depth 0–200 %, band Reset (from the plugin; not on screen yet) |
| Live display | In/out meters, GR meter, chain names, Modified lamp, all updating live |
| Presets | `Init`, `Clean Drum Glue`, `Parallel Smash`, `Tape Warmth` (the 18-preset library is Milestone 6) |

Not implemented yet: Dust and Lo-Fi (M3); crossfaded reordering, Stereo, Auto Gain Match (M4);
designed UI, EQ graph and analyzer (M5; the analyzer settings already exist as parameters);
preset library and module presets (M6).

Known limits, measured:

- **Saturation loudness.** Each curve's output is scaled by a level table measured on a drum loop
  peaking around -6 dBFS, so on that material a 0–24 dB drive sweep stays within 0.1 dB. Quieter
  material is matched less well: on a loop 8 dB quieter, the worst case is +5.7 dB louder (Transistor,
  24 dB drive). Auto Gain Match (M4) is the feature that matches loudness on any material.
- **CPU.** With every module on (two saturation stages at 2× oversampling, compressor, six bands),
  Drum Lab uses 1.3 % of real time on this Mac (0.9 % with oversampling off). The MPC Live II is
  several times slower, so expect very roughly 6–13 % per instance. That needs measuring on the
  device (checklist item 10). Oversampling Off is the main way to save CPU.

## M2 hardware results (MPC Live II, 2026-11-14)

Worked: everything off sounds identical; Parallel saturation keeps its level; the GR meter moves;
Glue/Punch/Smash feel different; the EQ is smooth with no zipper noise and the slopes and
Shelf/Bell switches work; swaps change the names and the sound; the macros work; presets load and
the Modified lamp lights and clears; project reload is fine. CPU meter as reported: "on 28-30,
off 26-30", so Drum Lab costs only a few percent.

Found and fixed in M2b:

- **Level meters frozen.** The plugin reports them exactly as in M1d (tested). The one new thing
  on the MAIN page was the GR meter's picture strip at 14,210 px, over the 12,288 px the MPC draws
  correctly (documented by both reference plugins). It is now 11,890 px, like every other strip.
- **Knobs did not follow a preset pick** (the sound did). The MPC does not re-read values after a
  preset or project load, so Drum Lab now reports every parameter to it after each load.
- **Tube, Transistor and Clip sounded alike.** Each curve now has its own voicing: Tape a low
  head bump and soft top, Tube low-mid warmth with a strong 2nd harmonic and a rolled-off top,
  Transistor a presence boost into an asymmetric clipper (gritty upper mids), Clip stays raw. The
  test checks every pair differs clearly (closest pair: 12.8 dB of harmonic/voicing difference).
- **Analog was very subtle.** It now adds about 1.4 % THD at full scale with no gain reduction,
  rising to about 4 % at 12 dB of reduction, with some even harmonics. Still a gain-cell colour,
  not a distortion stage.

## Hardware checklist for M2b (please run on the MPC Live II and report back)

Replace the folder in `VST2 Plugins/` with the new build, play drums, open Drum Lab.

1. MAIN: do the IN/OUT level meters move now? Does the GR meter on MAIN move by itself while
   you're not touching anything (Comp on, threshold low)?
2. Pick the preset `Parallel Smash`, then `Tape Warmth`: do the knobs on MAIN and on the module
   pages jump to the preset's values?
3. SAT: step through all six A Types at a moderate drive: do Tube, Transistor and Clip now sound
   different from each other?
4. COMP: Analog on and off with a few dB of GR: can you hear it now? Is it too much?

## Hardware checklist for M2 (done; kept for reference)

Install the new `build/dBerg Beats - VST - Drum Lab/` (replace the old folder; old projects that
used the M1 probe builds will not restore their probe settings). Put Drum Lab on a drum track or
your drum bus, play a beat, open the plugin. The pages are on the function keys: MAIN, SAT, COMP,
EQ 1, EQ 2.

1. MAIN: the drums sound the same with Drum Lab inserted (everything starts off). The meters move.
2. SAT: switch Sat On, raise A Drive, try each A Type. Do they sound clearly different? Any clicks
   when switching types or turning Sat On/Off during playback?
3. SAT: switch B On, try Routing Serial vs Parallel and A/B Balance. Does Parallel stay at a
   similar loudness?
4. COMP: Comp On, lower Threshold until the GR meter (COMP page bottom right, and MAIN) shows a few
   dB. Try Glue, Punch and Smash: do they feel different (Punch keeps the kick's attack, Smash
   squashes)? Try Analog.
5. COMP: Comp Mix around 40 % with Smash: does it work as parallel compression?
6. EQ 1 / EQ 2: EQ On, boost and cut each band. Do the knobs respond smoothly with no zipper noise?
   Try HP and LP slopes and the Low/High Shelf ↔ Bell switches.
7. MAIN: tap swap buttons. The names should swap and the sound should change (e.g. SAT before or
   after COMP). Expect a tiny click when the order changes during playback (crossfading comes in M4).
8. MAIN: Sat Amount, Comp Amount and EQ Depth on the right column: do they act as macros?
9. Presets: pick `Parallel Smash` and `Tape Warmth`. Does the Modified lamp light when you change
   something and go out when you re-pick the preset? Save the project, reload: same settings, same
   order?
10. CPU: note the CPU meter with Drum Lab on the track and everything switched on (Sat with both
    stages, Comp, EQ), with Oversample 2× and with Off.

## Milestone 1 findings (how live displays work on the MPC)

The MPC only redraws a value the plugin changes by itself when the parameter is **automatable**
and the plugin reports the change with **audioMasterAutomate**. Drum Lab does that from a small
low-priority thread 15 times a second. Film-strip widgets, the native Meter and value text all
redraw; the Plotter draws nothing. Found with three probe builds on a Live II (2026-11-14), after
reading Shapey EQ's MIT-licensed wrapper (github.com/3dthc/mpc-vst-plugins) and its hardware notes.
CTRL MixBus (AGPL, read for reference only, no code used) confirms the method and notes that live
numbers are best drawn as digit film strips. The detailed probe history is in this file's git
history.

## Parameters

The full list with ranges and defaults is [`plans/drum-lab-params.md`](../../plans/drum-lab-params.md).
Ids and order are permanent: new parameters are only ever appended. Parameter 0 (Output) is a
smoothed gain, because the MPC nudges parameter 0 on every load. Display parameters (meters, GR,
slot names, swap buttons, Modified) are automatable on purpose and are not stored in presets.

## Building and testing

```
python3 tools/build.py "plugins/Drum Lab" --target native     # needed once, for build/params.json
.sdk-tools/zigenv/bin/python3 "plugins/Drum Lab/skin_src/make_skin.py"   # after any UI change (needs Pillow, installed in that env)
python3 tools/build.py "plugins/Drum Lab"                      # native + arm32 + arm64 + folder
.sdk-tools/host_sim "plugins/Drum Lab/build/native/drum-lab.dylib" test --wav "plugins/Drum Lab/build/test.wav"
bash "plugins/Drum Lab/tests/run_tests.sh"                     # Drum Lab's own DSP and behaviour tests (66 checks)
.sdk-tools/zigenv/bin/python3 "plugins/Drum Lab/skin_src/preview_skin.py"  # approximate screen previews in build/skin-preview/
```

`host_sim` reports one expected warning: the saved state contains live meter values, so two
saves are never byte-identical.

`tests/plugin_test.cpp` checks, with numbers: bit-exact pass-through and constant latency; EQ
gain at chosen frequencies against the exact filter maths (within 0.1 dB); compressor gain
reduction per mode, attack, release, auto makeup, stereo link, sidechain HPF and Analog THD;
saturation harmonics per curve, aliasing with and without oversampling, loudness over the drive
range, parallel gain and the Amount macro; click-free switching of every on/off and type/slope
change; chain order, swaps, band reset, presets, Modified lamp, state save/reload; automatable
display parameters; stability at extreme settings; and desktop CPU.

## Project layout

- `src/DrumLab.cpp`: parameters, chain, master section, presets, display notifier.
- `src/dl_sat.h`, `src/dl_comp.h`, `src/dl_eq.h`: the three modules; `src/dl_util.h`: shared
  building blocks (fast log/exp, fades, delay, tilt, DC blocker, 2× half-band oversampler).
- `skin_src/make_skin.py`: generates the touch UI in `skins/`. Do not edit `skins/` by hand.
- `skin_src/preview_skin.py`: desktop layout preview of the skin.
- `tests/`: DSP and behaviour tests.

## Licence

MIT, as the rest of this repository. All DSP is original to this project, written from the RBJ
Audio EQ Cookbook formulas (public) and standard textbook designs (half-band FIR, feed-forward
log-domain compressor). Knob and toggle film strips come from the SDK UI kit (MIT); all other
artwork is generated by `skin_src/make_skin.py`.
