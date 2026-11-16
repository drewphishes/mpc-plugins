# DX7 patch player: native MPC preset integration

> ## STATUS (updated 2026-11-13): read this first in a new session
>
> **Decided**
> - Build a simple **DX7 patch player**: no library browser, no folder scanning, no categories, no patch editor.
> - Your 200–500 Dexed `.syx` patches become the plugin's **built-in programs**, browsed with the MPC's native preset selector.
> - Manufacturer **dBerg Beats**. The real plugin's name is not chosen yet; confirm it before scaffolding.
>
> **Done**
> - **DX7 Probe**, in `plugins/DX7 Probe/` (uid `DniR`): a test plugin with 500 programs and a tone whose pitch shows the active one.
>   - Builds clean; `host_sim` 19/19.
>   - Recall is correct in every restore order, checked with a scratch harness that isn't kept in the repo.
>   - Committed and pushed.
>
> **Existing plugin found (2026-11-16): try it before building anything.** [sd88me/mpc-vst-dx7](https://github.com/sd88me/mpc-vst-dx7), "Dexed (DX7)", GPL-3.0, v2.0.4.
> - **What it is:** it's built on this same SDK (`mpc_plugin.h`, `tools/build.py`, `host_sim`) and uses the Dexed/MSFA engine vendored from schwung-dx7.
> - **Which download to use:** since v2.0.3 it ships a `-mpc-sdk.zip` for the official `VST2 Plugins` route. **Use only that zip.** The `-armv7`/`-aarch64` zips install over root SSH, which is against this repo's rules.
> - **What it does:**
>   - reads `.syx` carts from `dx7_carts/` inside its plugin folder, including multi-bank files, with a RESCAN button;
>   - steps cart and patch with the data wheel and Q-Links, with name readouts;
>   - offers 64 favourites in the MPC's own PRESET menu (programs 1–64, renamed at run time and saved in `favourites.dat`);
>   - includes a full editor and GENERATE.
> - **What its authors checked:** mostly on a Force; one report from a Live II on OS 3.9.1 (unofficial install) with 4,508 carts. Not checked by us.
> - **Where it differs from this plan:** it is cart-based (32 patches per cart), not one flat list, and the native preset list holds 64 favourites, not the whole collection.
> - **If the user likes it but wants the flat list:** fork it (GPL is fine for personal use) and register the whole collection as programs, using the same `reset()` + `currentProgram()` pattern it already uses (`src/DexedPlugin.cpp:109-159`).
>
> **User tried it (2026-11-16):**
> - The `-mpc-sdk` build works on the Live II.
> - The gap: the MPC's preset list holds nothing useful until favourites are saved. Patches are reached only through the CARTRIDGES/CARTS page.
> - **Proposed next step: a personal fork** with a new name and uid, keeping all credits under GPL-3.0.
>   - In the constructor, after `cartDir_` is set (`src/DexedPlugin.cpp:124-127`), read every `.syx` voice and add one program per voice ahead of the favourites. Unpack the voices into memory: 500 × 156 B ≈ 78 KB.
>   - When one is picked, load it the way `loadFavourite()` does (`reset()` at `:150-159`).
>   - The program count is fixed at load, so new carts appear after the plugin is reloaded or the MPC restarts.
>   - Waiting for the user to choose between this fork and simply using its 64 favourites.
>
> **Waiting on**
> - The user runs the 8-item hardware checklist in `plugins/DX7 Probe/README.md` on the Live II, alongside the Drum Lab checklist.
>
> **On a fresh checkout**
> - `build/` isn't in git. Rebuild with `python3 tools/build.py "plugins/DX7 Probe"`.
>
> **Next, depending on the results**
> - **Checklist items 1–4 pass** (500 listed, the wheel and arrows step one at a time, the change is immediate, projects recall): build the real plugin as designed below:
>   1. write `tools/syx_to_presets.py` (dedupe, 24-character names, `presets.lock.json` for a stable order);
>   2. choose the FM engine: msfa (Apache-2.0) or Dexed (GPL-3.0). The user decided the licence doesn't matter: the plugin is for them and maybe a friend or two, never for sale. **Choose by sound**: start with msfa, compare a few favourite patches against Dexed by ear, and switch to Dexed's engine only if the user wants its "Mark I" character. With GPL, hand friends the source alongside the plugin;
>   3. write the plugin: Volume, Transpose, Fine tune and Polyphony, one program per voice, the 155-byte voice in the extra state, and the same `reset()` recall logic as `DX7Probe.cpp`;
>   4. profile polyphony for the Cortex-A17.
>   - **List layout the user wants:** one flat list (no 32-patch banks), grouped by sound type worked out from the patch names.
>     - The converter matches name keywords (e.g. `EP`/`E.PIANO`/`RHODES` → Keys, `BASS` → Bass, `BRASS`/`HORN` → Brass, `STR` → Strings, `ORGAN`, `BELL`/`MALLET`/`VIBE`, `PAD`, `CLAV`, `LEAD`, `SYN`, `FX`/`NOISE`).
>     - It writes a short prefix (`KEY`, `BAS`, `BRS`, …) and sorts by group. Anything unmatched goes to `OTH`.
>     - It also writes an editable `categories.csv`, so the user can fix wrong guesses and re-run.
>     - Patches added later are appended within the list (see "Keep order stable"). Old projects still recall the right sound because the voice is in the chunk.
>   - The user needs to say where their Dexed `.syx` files are on the Mac (Dexed usually keeps them in `~/Library/Application Support/DigitalSuburban/Dexed/Cartridges`; check).
> - **Item 2 fails** (no wheel or arrows on the selector): use the fallback at the end of this file, the Patch parameter with generated `replacementStrings`.
> - **Checklist item 9 (preset categories):**
>   - The user wants Bass/Lead/Pad/Pluck-style sections like the MPC's own instruments.
>   - The SDK documents no preset-category support. The planned fallback is category prefixes in the names (see "List layout").
>   - If **Host Asks** shows `C` or `M`, the MPC does query VST2 MIDI program names or categories. A second probe should then answer those queries (`effGetMidiProgramCategory` etc.; this needs a dispatcher wrapper like the probe's) to see whether real categories appear.
>   - If it shows `-` or only `U`, stay with prefixes. Note any `U` as an undocumented query.
> - **Item 1 fails** (500 too many or too slow): find the largest count that works and split the collection, or fall back the same way.

Date: 2026-11-13. This replaces the library-browser design in `plans/dx7-library-feasibility.md`. There is no browser, no folder scanning and no categories. The DX7 patches are the plugin's **built-in programs**, and the MPC's own preset selector browses them.

Tags: **[V-SDK]** = in this SDK's source or docs (path:line). **[HW]** = only a test on the Live II can settle it. **[ASSUMED]** = a reasonable inference that nothing in the repo states.

---

## 1. How an instrument registers presets with the host

Presets are **VST2 programs**, and the framework handles all of it. **[V-SDK]**

| Step | Where |
|---|---|
| The plugin calls `addProgram(name, plainValues)` in its constructor | `framework/mpc_plugin.h:368-371` |
| The program count is put in the effect when it is created, right after the constructor runs | `framework/mpc_plugin.h:795`, `:820` |
| The host selects program 0, then reads **every** program name by index | `docs/host-contract.md:33, 64`; `framework/mpc_plugin.h:664-666` |
| The user picks a preset → `effSetProgram` → `setProgram(i)` | `framework/mpc_plugin.h:660, 554-561` |
| "The MPC lists them in the plugin's preset selector, remembers the chosen program number in the project" | `docs/presets.md:5`, `docs/host-contract.md:65`, `.claude/skills/mpc-plugin-presets/SKILL.md:8` |

`setProgram(i)` stores the index in `currentProgram_`, writes the program's values into the parameters, and sets `stateLoadPending_`. The next audio block then calls your `reset()` on the audio thread (`framework/mpc_plugin.h:449`). The atomic release/acquire pair means `reset()` reliably sees the new `currentProgram()`.

Both examples use this mechanism: `examples/SimpleSynth/src/SimpleSynth.cpp:102-109` and `examples/DrumSynth/src/DrumSynth.cpp:68-76`.

## 2. Can it expose 200–500 named presets?

- **Code side: yes. [V-SDK]** `programs_` is a `std::vector` with no cap (`framework/mpc_plugin.h:621`). `numPrograms` is a 32-bit int. The host simulator enumerates any count (`tools/host-sim/host_sim.cpp:536-547`).
- **Names: at most 24 characters.** `kVstMaxProgNameLen = 24` (`framework/mpc_vst2_abi.h:237`, used at `mpc_plugin.h:663, 666`). DX7 voice names are 10 characters, so they fit with room for a prefix.
- **What the SDK doesn't say. [HW]**
  - No document states how many programs the MPC's selector handles well. All repo examples have 2–16.
  - The host reads all 500 names at load. That is 500 cheap string copies, so speed shouldn't be an issue **[ASSUMED]**, but how the list looks and scrolls at that size is unverified.

## 3. Can the presets ship with the plugin?

Yes, in two ways. Both are [V-SDK].

- **Compiled in (recommended).** Generate a C++ header with the voice bytes and names, include it, and call `addProgram` in a loop. 500 voices × 128 bytes ≈ 64 KB in the `.so`. No file I/O, nothing to lose on install.
- **Loaded from `Content/` in the constructor.** `mpc::readFile(mpc::contentPath("patches.bin"))` (`framework/mpc_resources.h:178-198`). This also works, because the constructor runs before the host reads the program count (`mpc_plugin.h:820` → `:795`).

  The trade-off: a missing or broken file means no presets, and a corrupted file changes the program count.

## 4. Can the preset list be generated from your `.syx` files?

**Yes, with a small Python script. The SDK has no converter or pre-build hook.** `tools/build.py` compiles `src/*.cpp` and copies `Content/` verbatim (`tools/build.py:16-17, 661-664`). So the script runs before `build.py` and writes a source file the build picks up.

Your `.syx` files are standard Yamaha DX7 dumps:
- 32-voice bulk dumps: 4104 bytes, `F0 43 0n 09 20 00`, 4096 bytes of data, checksum, `F7`;
- single-voice dumps: 163 bytes, `F0 43 0n 00 01 1B`, 155 bytes of data, checksum, `F7`.

## 5. Data wheel and preset arrows

- **Not documented. [HW]** The docs say only that programs appear in "the plugin's preset selector" (`docs/presets.md:5`). Nothing in the repo describes how that selector is driven: data wheel, arrows, touch scrolling.
- The selector is the MPC's own UI, not the plugin's. The plugin only answers "how many programs", "what is program *i* called" and "select program *i*". **[ASSUMED]** It therefore behaves the same for this plugin as for any VST2 plugin with programs.
- I could not verify from the repo whether it behaves like the Fabric, Jura or Mini D browser. Those are inMusic's own instruments, and they may use the MPC's preset files rather than VST2 programs.
- **This is the first thing to test on the Live II.** A probe build with ~500 dummy programs answers it before any FM code is written.

## 6. Saving and restoring the full voice with the project

**Yes, through documented APIs. [V-SDK]**

- The host saves **two** things:
  - the program number (`docs/host-contract.md:65`);
  - the state chunk (`docs/host-contract.md:67-71`), which carries `saveExtraState()` bytes (`framework/mpc_plugin.h:355-356, 506-509`).
- Put the 155-byte voice, its name and its program index in the extra state. A project then plays the right sound even if the preset list changes in a later version.
- **Unknown [HW]:** the order of the two restores. Does the host call `setProgram(n)` before or after `effSetChunk`?

  Design so it doesn't matter:
  - `loadExtraState()` stages the stored voice and its program index (UI thread, `docs/dsp-cookbook.md:225-237`).
  - In `reset()`:
    - if a staged chunk voice exists, use it and remember its index;
    - otherwise, if `currentProgram()` differs from the active index, load `kPatches[currentProgram()]`;
    - otherwise (a plain resume) do nothing.
  - A later `setProgram(n)` with the same index keeps the chunk voice. A different index means the user picked a new preset.
- **Cosmetic risk:** if a later version reorders the list, the selector may show a different *name* for an old project, while the *sound* stays correct. Avoid it by never reordering: append new patches at the end, as with parameter ids (AGENTS.md "Identity is permanent").

## 7. Does this need framework changes?

**No.** Everything goes through public, documented members of `mpc::Plugin`:

| Need | API |
|---|---|
| Register presets | `addProgram(name, {})`. An **empty** value list is legal: the loop at `mpc_plugin.h:559` then touches no parameters, so selecting a patch doesn't reset the user's volume. |
| React to a preset change | override `reset()` and read `currentProgram()` (`mpc_plugin.h:349, 547`). `DrumLab.cpp:344` already reads `currentProgram()`. |
| Store the voice in the project | `saveExtraState` / `loadExtraState` |
| Thread safety | built in. The new voice is swapped in on the audio thread from `reset()`, and the audio thread never does file I/O. |

**Side effect:** `reset()` should clear voices, so changing presets cuts sounding notes. That is the usual behaviour for a preset change. **[ASSUMED]** that this is acceptable to you.

**Not used:** mapping all 155 DX7 voice values to VST parameters (so that plain `addProgram` value lists would carry the voice). It works, but it adds ~155 hidden parameters, and a patch change would arrive as 155 separate parameter writes during playback. A player doesn't need it.

---

## Proposed design

**Plugin: "DX7 Player"** (working name), instrument, dBerg Beats.

- **Parameters** (few and fixed; ids permanent):
  1. Volume (parameter 0, harmless);
  2. Transpose;
  3. Fine tune;
  4. Polyphony or Mono;
  5. optionally Velocity sensitivity and Mod-wheel depth.

  One page, four knobs. No patch editor.
- **Presets:** one built-in program per DX7 voice, in the order of the manifest below.
- **Engine:** a 6-operator FM core (msfa, Apache-2.0, or Dexed's GPL-3.0 fork, which makes the plugin GPL-3.0). Polyphony capped for the Live II's Cortex-A17, measured with `host_sim` and on hardware.

**Converting your collection: one script, run on the Mac**

```
plugins/DX7 Player/
  syx/                     ← drop your Dexed .syx files here (any subfolders)
  tools/syx_to_presets.py  ← the converter
  presets.lock.json        ← generated, committed: the permanent order
  src/dx7_patches.h        ← generated, committed: names + 128-byte voices
```

1. Read every `.syx` file recursively. Accept 4104-byte bulk dumps and 163-byte single voices (packing single voices to the 128-byte format). Skip files whose checksum fails, with a warning.
2. **Deduplicate** by the voice bytes ignoring the name field. Dexed collections often hold the same ROM banks several times.
3. **Name each preset** within 24 characters:
   - the voice name, trimmed;
   - optionally a short prefix from the folder, e.g. `EP E.PIANO 1`, so related patches sort together in a list that has no categories;
   - a `#2` suffix where names collide.
4. **Keep order stable:** `presets.lock.json` lists the voices already assigned, by content hash. Known voices keep their index, and new ones are appended. Removing a `.syx` file marks its entries retired instead of shifting the list, so old projects keep their names.
5. Write `src/dx7_patches.h` (`{ "name", {128 bytes} }` × N) and print a summary: files read, voices found, duplicates dropped, final count.

The flow becomes: `python3 "plugins/DX7 Player/tools/syx_to_presets.py"`, then `python3 tools/build.py "plugins/DX7 Player"`, then copy or deploy. The converter is under ~200 lines of standard-library Python.

## Before writing the synth: a probe build

A tiny instrument with **500 dummy programs** named `001 TEST`…`500 TEST`, whose sine-tone pitch follows the program number. It answers every open question on the Live II in a few minutes:

1. Do all 500 appear in the preset selector, and how long does the plugin take to load?
2. Do the data wheel, the preset arrows and touch scrolling step through them?
3. Does a change take effect immediately?
4. After saving and reloading a project, does it come back on the right program and pitch? Comparing the logged order of `setProgram` and `effSetChunk` settles the ordering question.
5. Do `.xpl` user presets saved from the MPC show up alongside the built-in programs?

If item 2 fails (no wheel or arrows on the selector), the fallback with the least extra interface is a single **Patch** parameter on the plugin's page whose value text is the patch name. Programs then still exist for the native list. That fallback has its own [HW] question, how evenly the data wheel steps through a plain parameter (`docs/host-contract.md:59`), and stepping evenly would need `replacementStrings` that list all 500 names in the generated skin (`docs/ui-reference.md:312-340`).
