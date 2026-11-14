# Drum Lab

A drum-bus processor for Akai MPC standalone hardware, by dBerg Beats: Dust, Lo-Fi,
Saturation, Compression and a six-band EQ in a reorderable chain, followed by a Stereo
section, auto gain matching and master controls. The full specification and the feasibility
report are in [`plans/drum-lab-feasibility.md`](../../plans/drum-lab-feasibility.md).

**Current state: Milestone 1c, the editor probe build.** It does not process the sound yet.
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

A clue in these results: with automation recording armed, not even the automatable LFO B
was recorded. A normal host records those calls, so the MPC is dropping them. The likely
reason is that SDK plugins report **no editor of their own**. Commercial plugins (for example
ones built with JUCE) report one and send these calls from the editor's idle tick on the UI
thread. The MPC already treats editor and no-editor plugins differently in one documented
way (the parameter-0 nudge).

**Milestone 1c** therefore reports a blank editor (the MPC never shows it) and:

- sends the same calls from the editor idle tick on the UI thread, if the MPC provides one
- adds a fifth Notify setting, **Gesture**: each update is wrapped in "begin edit / end edit",
  exactly what an editor does when you drag one of its knobs
- **beeps a diagnosis** every time you change Notify to anything but Off: **two high beeps** =
  the MPC is sending editor idle calls, **one low beep** = it isn't

## Hardware checklist for M1c (please run on the MPC Live II and report back)

Replace the folder in `VST2 Plugins/` with the new `build/dBerg Beats - VST - Drum Lab/`, put
Drum Lab on a drum track, play drums, open the plugin.

1. Does the plugin still load and show its MAIN and PROBE pages as before? (Reporting an editor
   could change how the MPC opens it.)
2. On PROBE, turn Notify from Off to Automate. Do you hear two high beeps or one low beep?
3. For each of **Automate, Upd Display, Both, Gesture**: does anything move by itself on PROBE
   (meters A/B, wave, dots) or on MAIN (level meters, Modified lamp when Output is turned down,
   module names after a swap)? Any stutter or freeze?
4. On the setting that works best, arm automation recording for a few seconds of playback:
   does anything get recorded that you didn't touch?

If nothing moves and the beep is low, the next probe is a different route again. That result
still narrows it down.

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
| 4–7 | In L/R, Out L/R | display | Peak meters, -60 … 0 dBFS, 20 dB/s release |
| 8–12 | Slot 1–5 | display | Module names in chain order (mirror of the saved order) |
| 13–16 | Swap 1-2 … 4-5 | tap | Every tap flips the button; each flip swaps two neighbouring modules and beeps (probe). 3-4 and 4-5 are automatable, 1-2 and 2-3 are not |
| 17 | Modified | display | Lamp |
| 18 | LFO Rate | 0.05 … 2 Hz | Probe only |
| 19 | Probe LFO | display | Probe only |
| 20–27 | Curve 1–8 | display | Probe only |
| 28–29 | XY Freq, XY Gain | 20 Hz … 20 kHz, ±18 dB | Probe only (future EQ point dragging) |
| 30 | Numeric | 0 … 100 | Probe only (passed on hardware; no longer on screen) |
| 31 | Notify | Off / Automate / Upd Display / Both / Gesture | M1b probe: how display values are pushed to the screen |
| 32 | LFO B | display | M1b probe: same as Probe LFO, but declared automatable |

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
