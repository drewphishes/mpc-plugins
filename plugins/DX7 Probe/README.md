# DX7 Probe (dBerg Beats)

A **hardware test**, not a synth. It finds out whether the planned DX7 patch player can use the MPC's own preset selector for 200–500 DX7 patches. The design it tests is in `plans/dx7-native-presets.md`.

## What it does

- Registers **500 built-in programs** named `000 Probe -12st` … `499 Probe +7st`. They are registered with `addProgram(name, {})`, exactly as the real plugin will register DX7 patches.
- Plays a soft sine-plus-overtone tone. **The pitch tells you which program is active**: program *i* plays the note you press shifted by `(i % 25) − 12` semitones.
  - `000` is an octave down;
  - `012` is at pitch;
  - `024` is an octave up;
  - the pattern repeats every 25 programs (`025` is an octave down again).
- Saves the active patch number in the project's plugin state, as the real plugin will save the full DX7 voice.

| Control | What it is |
|---|---|
| **Volume** | Master level (parameter 0). |
| **Release** | Note release time. |
| **Patch** | The fallback selector. It shows the active patch's name; turning it changes the patch without using the preset list. |
| **Recall** | Read-only. Shows the last four patch-selection events, newest on the right. **C** = project or preset state loaded. **S** = the MPC re-applied the saved program and the probe kept the saved patch. **P** = a preset was picked in the selector. **K** = the Patch control changed the patch. Leave the page and come back if it doesn't seem to update. |
| **Host Asks** (HOST page) | Read-only. Records whether the MPC asks the plugin about **preset categories** (Bass, Lead, Pad… sections). **-** = never asked. **C** = asked whether the plugin has MIDI program names. **D** = asked for the old VST2 program-category count. **M** = asked for a MIDI program name or category. **U** = asked some other, undocumented question. The probe's answers are unchanged; it only listens. |

## Install

1. MPC OS **3.10.1 or later**, with **Preferences → Enhancements (Beta) → Enable Enhancements** and **External Plugin Support** turned on.
2. Copy `build/dBerg Beats - VST - DX7 Probe/` into `VST2 Plugins` at the root of the internal drive, a USB drive or an SD card. You can also use `tools/mpc_remote.py`.
3. On an instrument track, choose plugin program → browse → **External Plugins** → **DX7 Probe**.

## Hardware checklist (Live II)

Write down the answer to each item. Items 1–4 decide whether the real plugin can rely on the native preset selector.

1. **Count and load time.** Does the plugin load in a reasonable time? Does the preset selector list all 500, from `000 Probe -12st` to `499 Probe +7st`?
2. **Navigation.** In the preset selector, do each of these step through the presets one at a time, without skipping?
   - the **data wheel**
   - the **preset arrows / − + buttons**
   - **touch scrolling**

   Does the list stay usable at 500 entries?
3. **Immediate change.** Hold a note or play a pattern and change presets. Does the pitch change straight away? (Notes cut on a change; that's expected.) Is the Patch control's name updated without leaving the page?
4. **Project recall.**
   1. Pick preset `037 Probe +0st`, then save the project.
   2. Pick another preset, then reload the project.
   3. Check: is the selector back on `037`, does it play at pitch, and what does **Recall** show (e.g. `C`, `CS`, `SC`)?
5. **Fallback selector.** Turn **Patch** with the data wheel and with its Q-Link. Does it step one patch at a time or jump? Does a double-tap overlay make choosing easier?
6. **User presets.** Save a user preset from the plugin's preset menu (if offered). Does it appear in the same list as the 500 built-ins, or separately? Does it recall the right pitch?
7. **Two instances.** Put the probe on two tracks with different presets, then save and reload. Does each come back right?
8. **Stability.** Play fast while scrolling presets for a minute. Are there any crashes, clicks beyond the expected note cut, or CPU warnings?
9. **Preset categories.** After loading the plugin, opening the preset selector and scrolling a little, go to the **HOST** page. What does **Host Asks** show? Leave the page and come back if needed. Also, does the selector have any category or filter option for this plugin?

## Notes

- Licence: MIT; all code here is original.
- CPU: up to 8 voices of table-lookup sine; well under one percent of a core.
- Delete the plugin folder when testing is done. Projects using it will then load without it.
