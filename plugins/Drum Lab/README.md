# Drum Lab

A drum-bus processor for Akai MPC standalone hardware, by dBerg Beats: Dust, Lo-Fi,
Saturation, Compression and a six-band EQ in a reorderable chain, followed by a Stereo
section, auto gain matching and master controls. The full specification and the feasibility
report are in [`plans/drum-lab-feasibility.md`](../../plans/drum-lab-feasibility.md).

**Current state: Milestone 1d, the live display probe build (passed on a Live II).** It does not process the sound yet.
It is a clean stereo pass-through with master controls and metering, plus a PROBE page that
tests, on a real MPC, the screen features the full design depends on.

Requirements: MPC OS 3.10.1 or later, with **Preferences → Enhancements (Beta) → Enable
Enhancements** and **External Plugin Support** both switched on.

## Hardware results so far

**Milestone 1 (MPC Live II, 2026-11-14).** Passed: loads and passes audio unchanged (1),
bypass is click-free (4), Q-Links (7), the XY pad (10), the numeric keypad (11), automation
lists only the right parameters (12), CPU with and without Drum Lab is about the same (13).
Failed: every value the plugin writes by itself stayed frozen on screen: the level meters (2),
the Modified lamp (3), the probe meter, plot and curve dots (8, 9) and the module names (5, 6).

Why: M1 only stored those values inside the plugin. It never told the MPC they had changed,
and the MPC turns out not to re-read them by itself. The swap buttons had a second problem:
the plugin reset each button to Off behind the MPC's back, so the MPC still thought it was On
and the next tap just turned it Off.

**Milestone 1b** changes two things:

- A **Notify** setting (PROBE page, bottom left, also on its Q-Link) tries the two standard ways
  for a plugin to tell the host "this value changed": **Automate** (25 times a second, only for
  values that moved), **Upd Display** (asks the MPC to re-read every value, 4 times a second) and
  **Both**. It starts **Off**, so the plugin behaves like M1 until you change it.
- Swap buttons now count **every** tap (the button flipping On or Off both mean "swap"), and each
  swap plays a short quiet **beep**, so you can hear that the tap arrived even if the screen
  does not change.

**M1b results (MPC Live II, 2026-11-14).**

- All four swap buttons beep on every tap, so screen taps reach the plugin whether or not the
  parameter is automatable.
- **Notify = Automate, Upd Display and Both: nothing redraws.** Meters A and B, the wave, the
  dots, the LEVEL meters, the Modified lamp and the module names all stay frozen on every
  setting. Leaving the page and coming back doesn't update them either.
- Every setting is stable: no stutter, freeze or CPU rise, and nothing gets recorded into
  automation.
- After a project save/reload there is no beep on load. The names still don't show the
  swapped order.

**What other plugins do.** Shapey EQ ([3dthc/Shapey-MPC](https://github.com/3dthc/Shapey-MPC), MIT) shows
a live 72-bar analyzer on the MPC. Its wrapper ([3dthc/mpc-vst-plugins](https://github.com/3dthc/mpc-vst-plugins),
MIT) and its hardware notes show what M1/M1b got wrong:

1. The bars are **film-strip Knob widgets with no touch action**, not the `Meter` widget. Their
   notes say the native `Meter` widget is broken on the device.
2. Every parameter is **automatable**. Our meters, slot names, Modified lamp and curve dots were
   all non-automatable, and the only automatable one (LFO B) was drawn with a `Meter`.
3. The plugin calls `audioMasterAutomate` for each value that changed, about 10 times a second.
   Their notes warn that doing this from the audio thread made a Live III's audio stall for about
   20 ms every few seconds, so their fix sends it from a separate thread.

**Milestone 1d** does exactly that: film-strip meters, lamp and dots, automatable display
parameters, updates 15 times a second, sent from Drum Lab's own low-priority thread by default.
(The M1c "editor" experiment was dropped and never went on the MPC.) The cost: the display
parameters now appear in automation lists.

**M1d results (MPC Live II, 2026-11-14): live displays work.**

- MAIN: the LEVEL bars move with the drums (IN before Output, OUT after it, as designed), the
  `in L` / `out L` numbers change, the Modified lamp lights and clears, and the module names swap
  straight away.
- PROBE: bar A (film strip), bar B (native Meter) and the curve dots all move. The **Plotter draws
  nothing at all**, so it won't be used (a GR history would have to be film strips).
- Own thread and Audio thread both move the bars with no stutter, crackle or CPU change. Own thread
  stays the default (the safer one per the Shapey wrapper's Live III notes).
- Nothing is recorded into automation on its own.

So the key requirement is that **display parameters must be automatable and reported with
audioMasterAutomate**. With that, even the native Meter redraws on a Live II. Value text also
redrew here, but CTRL MixBus's notes say text relies on UpdateDisplay on other units, so live
numbers in the final UI will still be digit film strips to be safe.

## M1d hardware checklist (done; kept for reference)

Replace the folder in `VST2 Plugins/` with the new `build/dBerg Beats - VST - Drum Lab/`, put
Drum Lab on a drum track, play drums, open the plugin. Notify starts on **Own thread**.

1. MAIN: do the LEVEL bars move with the drums? Do the `in L` / `out L` numbers change? (The numbers
   staying frozen while the bars move is expected; see the note below the checklist.)
2. MAIN: turn Output down. Does the MODIFIED lamp light? Pick the preset `Init`: does it go out?
3. MAIN: tap a swap button (it beeps). Do the module names swap straight away?
4. PROBE box 1: does bar **A** (film strip) move? Bar **B** (native Meter)? The wave?
5. PROBE box 2: do the dots ripple?
6. Any stutter, crackle, dropouts or lag while the bars move? Has the CPU meter gone up?
7. Set Notify to **Audio thread** and repeat 1 and 6: any difference?
8. Look at the automation parameter list: the meter, slot and LFO parameters are now offered. Is
   anything recorded on its own while automation recording is armed?

Note: CTRL MixBus ([tonyalonsotech/CTRL-MixBus](https://github.com/tonyalonsotech/CTRL-MixBus), AGPL, read for
reference only, no code used) uses the same route and documents that plain value text only redraws on a full
UpdateDisplay, which closes the MPC's PRESET popup if repeated. Its live dB numbers are therefore film strips of
digits too. The final Drum Lab will do the same for any live number.

## M1b hardware checklist (done; kept for reference)

Install the folder `build/dBerg Beats - VST - Drum Lab/` into `VST2 Plugins/` on a drive
(replace the old one), put Drum Lab on an insert of a track with drums playing, and open the
plugin screen.

**With Notify = Off** (the default)

1. On MAIN, tap each of the four swap buttons (⇄) once. Do you hear a short beep each time?
   Tell me for each button: 1-2, 2-3, 3-4, 4-5. (1-2 and 2-3 are set up differently from 3-4
   and 4-5 on purpose.)

**With Notify = Automate** (PROBE page, turn the bottom-left knob)

2. PROBE box 1: do meter **A**, meter **B** and the wave trace move? (Tell me A and B separately.)
3. PROBE box 2: do the dots ripple?
4. MAIN: do the LEVEL meters move? Turn Output down: does the MODIFIED lamp light?
5. MAIN: tap a swap button: do the module names change straight away?
6. Any stutter, lag, audio dropouts or a frozen screen? Has the CPU meter gone up?
7. Arm automation recording for a few seconds of playback, then look at the automation: did
   anything get recorded that you didn't touch (meter or LFO lanes)?

**With Notify = Upd Display**, then **Both**

8. Repeat 2–6 for each setting.

**Last**

9. Set Notify to whichever setting worked best, swap a few modules, save the project, reload
   it: are the module names in the swapped order? Is the beep gone after loading (no beep
   unless you tap)?

If the MPC freezes on any setting, restart it, and tell me which setting. That route is then
ruled out. If nothing redraws on any setting, the final plugin gets a static UI (knobs and
switches, no live meters or analyzer). The sound processing is unaffected either way.

The M1 checklist and its results are in this file's git history (commit before M1b).

## Parameters

| # | Name | Range | Notes |
|---|---|---|---|
| 0 | Output | -24 … +12 dB | Final level. Parameter 0 is nudged by the MPC on load, so it is only a smoothed gain |
| 1 | Input | -24 … +24 dB | Gain into the processing chain (not applied to the dry path) |
| 2 | Mix | 0 … 100 % | Processed vs. dry |
| 3 | Bypass | Off / On | Crossfaded |
| 4–7 | In L/R, Out L/R | display | Peak meters, -60 … 0 dBFS, 20 dB/s release. Display parameters are automatable on purpose (the MPC ignores updates otherwise) |
| 8–12 | Slot 1–5 | display | Module names in chain order (mirror of the saved order) |
| 13–16 | Swap 1-2 … 4-5 | tap | Every tap flips the button; each flip swaps two neighbouring modules and beeps (probe) |
| 17 | Modified | display | Lamp |
| 18 | LFO Rate | 0.05 … 2 Hz | Probe only |
| 19 | Probe LFO | display | Probe only |
| 20–27 | Curve 1–8 | display | Probe only |
| 28–29 | XY Freq, XY Gain | 20 Hz … 20 kHz, ±18 dB | Probe only (future EQ point dragging) |
| 30 | Numeric | 0 … 100 | Probe only (passed on hardware; no longer on screen) |
| 31 | Notify | Off / Audio thread / Own thread | How display values are pushed to the screen (default Own thread) |
| 32 | LFO B | display | Probe only: same as Probe LFO, drawn with the native Meter for comparison |

Parameters 4–32 will change before release. The master parameter ids (`out`, `in`, `mix`,
`bypass`) and the plugin id `DJe7` are permanent.

## Building and testing

```
python3 tools/build.py "plugins/Drum Lab" --target native     # needed once, for build/params.json
.sdk-tools/zigenv/bin/python3 "plugins/Drum Lab/skin_src/make_skin.py"   # after any UI change (needs Pillow, installed in that env)
python3 tools/build.py "plugins/Drum Lab"                      # native + arm32 + arm64 + folder
.sdk-tools/host_sim "plugins/Drum Lab/build/native/drum-lab.dylib" test --wav "plugins/Drum Lab/build/test.wav"
bash "plugins/Drum Lab/tests/run_tests.sh"                     # Drum Lab's own behaviour tests
.sdk-tools/zigenv/bin/python3 "plugins/Drum Lab/skin_src/preview_skin.py"  # approximate screen previews in build/skin-preview/
```

`host_sim` reports one expected warning: the saved state contains live meter values, so two
saves are never byte-identical.

## Project layout

- `src/DrumLab.cpp`: parameters, DSP, module-order state.
- `skin_src/make_skin.py`: generates the hand-written touch UI in `skins/` (TUI.json,
  Q-Links.json, PNG artwork). Do not edit `skins/` by hand; edit the generator.
- `skin_src/preview_skin.py`: desktop layout preview of the skin.
- `tests/`: behaviour tests (pass-through, bypass, meters, swap, state save/reload, notify routes).
- `build/`: build output, including the deployable `dBerg Beats - VST - Drum Lab` folder.

## Licence

MIT, as the rest of this repository. Knob and toggle film strips come from the SDK UI kit
(MIT). All other artwork is generated by `skin_src/make_skin.py`.
