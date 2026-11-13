# Drum Lab

A drum-bus processor for Akai MPC standalone hardware, by dBerg Beats: Dust, Lo-Fi,
Saturation, Compression and a six-band EQ in a reorderable chain, followed by a Stereo
section, auto gain matching and master controls. The full specification and the feasibility
report are in [`plans/drum-lab-feasibility.md`](../../plans/drum-lab-feasibility.md).

**Current state: Milestone 1, the foundation and hardware probe build.** It does not process
the sound yet. It is a clean stereo pass-through with master controls and metering, plus a
PROBE page that tests, on a real MPC, the screen features the full design depends on.

Requirements: MPC OS 3.10.1 or later, with **Preferences → Enhancements (Beta) → Enable
Enhancements** and **External Plugin Support** both switched on.

## What works in this build

| Feature | Status |
|---|---|
| Stereo pass-through | Bit-exact at default settings (tested) |
| Output, Input, Mix, Bypass | Smoothed. Bypass is a 10 ms crossfade to the untouched input |
| I/O peak meters | Plugin-driven display parameters; need a hardware check |
| Signal-chain strip with swap buttons | The order is stored and saved with the project (tested). There is no audio effect yet because the modules don't exist yet |
| Modified lamp | Lights when the master values differ from the selected built-in preset |
| Presets | `Init`, `Probe Hot` (master values only) |
| PROBE page | Meter, plotter, dotted curve, XY pad, numeric keypad, for the hardware checks below |

Not implemented yet: every processing module, Stereo, Auto Gain Match, analyzer, factory
presets (Milestones 2–6).

CPU: negligible (0.03 % of a desktop core per block in the simulator). It still has to be
measured on the MPC.

## Hardware checklist (please run on the MPC Live II and report back)

Install the folder `build/dBerg Beats - VST - Drum Lab/` into `VST2 Plugins/` on a drive, put
Drum Lab on an insert of a track or program with drums playing, and open the plugin screen.

**MAIN page**

1. The plugin loads, and the drums sound exactly the same with Drum Lab inserted.
2. The **LEVEL** meters move with the drums (IN and OUT bars, and the `in L` / `out L` values).
3. Turn **Output** down: the OUT meter drops and the **MODIFIED** lamp lights. Pick the preset
   `Init` again: the lamp goes out.
4. **Bypass** on/off: no click; the OUT meter jumps back to the IN level.
5. Tap each **swap** button (⇄) once. Do the module names swap on **one** tap? (If it needs two
   taps, or the names don't change until you leave and re-open the page, tell me which.)
6. Swap a few modules, save the project, reload it: same order? Same Output setting?
7. Turn the Q-Links beside the left column: they should move Output / Input / Mix / Bypass.

**PROBE page**

8. Box 1: the bar meter and the wave trace move by themselves (a slow wave, about 4 s per cycle).
9. Box 2: the 8 dots ripple like a wave.
10. Box 3: dragging on the pad moves the ring, and the two values below follow your finger.
11. Box 4: double-tap **Numeric** (bottom left). Does a keypad appear, and does typing a value work?
12. Automation: arm automation and move a knob. Only Output/Input/Mix/Bypass, LFO Rate, XY
    Freq/Gain and Numeric should be offered; no meter or slot lanes should appear.
13. CPU: note the MPC's CPU meter with and without Drum Lab on the track.

Items 2, 3, 5, 8 and 9 decide whether the final plugin can have live meters, a spectrum
analyzer and an EQ curve (see section 2 of the feasibility report).

## Parameters

| # | Name | Range | Notes |
|---|---|---|---|
| 0 | Output | -24 … +12 dB | Final level. Parameter 0 is nudged by the MPC on load, so it is only a smoothed gain |
| 1 | Input | -24 … +24 dB | Gain into the processing chain (not applied to the dry path) |
| 2 | Mix | 0 … 100 % | Processed vs. dry |
| 3 | Bypass | Off / On | Crossfaded |
| 4–7 | In L/R, Out L/R | display | Peak meters, -60 … 0 dBFS, 20 dB/s release |
| 8–12 | Slot 1–5 | display | Module names in chain order (mirror of the saved order) |
| 13–16 | Swap 1-2 … 4-5 | tap | Swap two neighbouring modules; the plugin resets the button |
| 17 | Modified | display | Lamp |
| 18 | LFO Rate | 0.05 … 2 Hz | Probe only |
| 19 | Probe LFO | display | Probe only |
| 20–27 | Curve 1–8 | display | Probe only |
| 28–29 | XY Freq, XY Gain | 20 Hz … 20 kHz, ±18 dB | Probe only (future EQ point dragging) |
| 30 | Numeric | 0 … 100 | Probe only |

Parameters 4–30 will change before release. The master parameter ids (`out`, `in`, `mix`,
`bypass`) and the plugin id `DJe7` are permanent.

## Building and testing

```
python3 tools/build.py "plugins/Drum Lab" --target native     # needed once, for build/params.json
python3 "plugins/Drum Lab/skin_src/make_skin.py"              # after any UI change
python3 tools/build.py "plugins/Drum Lab"                      # native + arm32 + arm64 + folder
.sdk-tools/host_sim "plugins/Drum Lab/build/native/drum-lab.dylib" test --wav "plugins/Drum Lab/build/test.wav"
bash "plugins/Drum Lab/tests/run_tests.sh"                     # Drum Lab's own behaviour tests
python3 "plugins/Drum Lab/skin_src/preview_skin.py"           # approximate screen previews in build/skin-preview/
```

`host_sim` reports one expected warning: the saved state contains live meter values, so two
saves are never byte-identical.

## Project layout

- `src/DrumLab.cpp`: parameters, DSP, module-order state.
- `skin_src/make_skin.py`: generates the hand-written touch UI in `skins/` (TUI.json,
  Q-Links.json, PNG artwork). Do not edit `skins/` by hand; edit the generator.
- `skin_src/preview_skin.py`: desktop layout preview of the skin.
- `tests/`: behaviour tests (pass-through, bypass, meters, swap, state save/reload).
- `build/`: build output, including the deployable `dBerg Beats - VST - Drum Lab` folder.

## Licence

MIT, as the rest of this repository. Knob and toggle film strips come from the SDK UI kit
(MIT). All other artwork is generated by `skin_src/make_skin.py`.
