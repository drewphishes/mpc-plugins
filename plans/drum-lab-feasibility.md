# dBerg Drum Lab — Phase 0 feasibility report and development plan

Date: 2026-11-13 · Manufacturer: dBerg Beats · Target: MPC Live II, MPC OS 3.10.1+

> ## STATUS (updated 2026-11-14) — read this first in a new session
>
> - **Plan approved by the user** (all the §2 "what we build instead" changes are accepted). Plugin name **Drum Lab**, manufacturer **dBerg Beats**, uid `DJe7` (permanent).
> - **M1 hardware results (Live II, 2026-11-14):** pass-through, click-free bypass, Q-Links, XY pad, numeric keypad, automation list and CPU all OK. **Every plugin-written value stayed frozen on screen** (meters, Modified lamp, probe meter/plot/dots, slot names). Cause: M1 stored display values without notifying the host, and the MPC does not poll. Swap buttons also broke because the plugin reset them behind the host's back.
> - **M1b (redraw probe) is done on the computer:** a `Notify` parameter (Off / Automate / Upd Display / Both) tries `audioMasterAutomate` (25 Hz, changed values only) and `audioMasterUpdateDisplay` (4 Hz) from the audio thread; swap buttons are edge-triggered (any flip = swap) and beep; LFO B is an automatable twin of the probe LFO. Builds clean, host_sim 0 failures, `run_tests.sh` 17/17. Committed and pushed.
> - **M1b hardware results (Live II, 2026-11-14):** swap taps all reach the plugin (beep on all four, automatable or not). With Notify = Automate, Upd Display or Both, sent from the audio thread, nothing the plugin writes appears on screen (meters, LFO A/B, dots, lamp, slot names), not even after re-opening the page or a project reload. All stable. **Armed automation recording did not record the automatable LFO B either, so the MPC drops these calls outright.**
> - The user pointed to **Shapey EQ** (github.com/3dthc/Shapey-MPC, MIT), which has a live 72-bar analyzer. Its wrapper (github.com/3dthc/mpc-vst-plugins @ 8608070, MIT, `wrapper/vst2_wrap.c` `rev_scan`, `docs/NOTES.md`) shows the working route: **film-strip `Knob` widgets (no actions) bound to automatable parameters, plus `audioMasterAutomate` for each changed value at ~10 Hz**. No editor, no UpdateDisplay (that rebuilds the page and closes the PRESET popup). The native `Meter` widget is reported broken on device. Automate from the audio thread stalled a Live III's audio ~20 ms every few seconds, hence their optional own thread. M1/M1b failed because our display params were non-automatable and drawn with Meter/Slider/Indicator widgets.
> - Corroborated by **CTRL MixBus** (github.com/tonyalonsotech/CTRL-MixBus, **AGPL: reference only, copy nothing**): same wrapper with `DISPLAY_REV_THREAD` (own thread, 100 ms) and no UpdateDisplay; film-strip meters ≤ 12288 px; live dB numbers are digit film strips because value text only redraws on UpdateDisplay (which closes the PRESET popup).
> - M1c (blank editor) was built but superseded before going on hardware; its framework change was reverted.
> - **M1d is done on the computer:** film-strip meters/lamp/dots, all display params automatable, Notify = Off / Audio thread / Own thread (default; a 15 Hz notifier thread started in `prepare()`, joined in the destructor), UpdateDisplay only after a swap. Builds clean, host_sim 0 failures, `run_tests.sh` 18/18.
> - **M1d hardware results (Live II, 2026-11-14): PASS. Live UI is go.** Film-strip meters, the native Meter, curve dots, the Modified lamp (film strip), value text and slot names all redraw live. The **Plotter draws nothing** (don't use it). Own thread and Audio thread both smooth, no CPU change, nothing recorded into automation. Rule: display params automatable + audioMasterAutomate from the 15 Hz notifier thread.
> - **Full master spec**: pasted by the user 2026-11-14 (it was on the other computer). Its points are reflected in `plans/drum-lab-params.md`; ask the user if a later milestone needs its exact wording.
> - **Parameter list FROZEN (M2, 2026-11-14)**: `plans/drum-lab-params.md`, 92 parameters, append-only from now on. The probe parameters are gone.
> - **M2 (core DSP) is done on the computer**: `src/dl_sat.h` (2 stages, 6 curves, serial/parallel, 2x half-band oversampling, constant 15-sample latency), `src/dl_comp.h` (Glue RMS / Punch peak+2-stage release / Smash, Clean/Analog, auto release/makeup, SC HPF, link), `src/dl_eq.h` (6 RBJ bands, 12/24/48 slopes, glides, click-free switching), chain in the saved order, band resets, 4 test presets, M2 test UI (MAIN, SAT, COMP, EQ 1, EQ 2). Builds clean, host_sim 0 failures, `run_tests.sh` 64/64 numeric checks. Desktop CPU 1.3 % with everything on.
> - **M2 hardware results (Live II, 2026-11-14):** sound, EQ, comp modes, GR meter, swaps, macros, presets, lamp, reload all OK; CPU meter "on 28-30, off 26-30". Problems: level meters frozen, knobs not following preset picks, Tube/Transistor/Clip alike, Analog too subtle.
> - **M2b fixes (on the computer, tests 66/66):** GR strip was 14,210 px (> 12,288 limit) on the same page as the frozen meters, now 11,890; every parameter is reported to the host after each preset/project load (`reset()` marks 0..76 dirty); per-curve voicing filters (Tape head bump, Tube biased tanh + warmth, Transistor presence into asymmetric clip), loudness table re-measured; Analog ~1.4 % THD at 0 GR rising with GR, DC-blocked.
> - **Waiting on**: the 4-item M2b checklist in `plugins/Drum Lab/README.md`. If the level meters are still frozen, the GR strip theory is wrong: compare with M1d (meters at params 4-7, worked) and look for another MAIN-page difference.
> - **Next**: M3 (Lo-Fi with SP-1200/MPC60-inspired models, Dust with Vinyl/Tape/Mechanical layers), appended to the parameter list with a draft for approval first.
> - Known: the SDK's `mpc::dsp::Smoother` stalls ~1e-5 short of its target in float (Drum Lab uses `dl::Fade` for Bypass/Mix instead); reported for the SDK docs/framework session.
> - `build/` is not in git. On a fresh checkout, rebuild first: `python3 tools/build.py "plugins/Drum Lab" --target native`, then `.sdk-tools/zigenv/bin/python3 "plugins/Drum Lab/skin_src/make_skin.py"` (Pillow: `.sdk-tools/zigenv/bin/python3 -m pip install pillow`), then `python3 tools/build.py "plugins/Drum Lab"`.

Every statement below is tagged:

- **[V-SDK]** verified from this SDK's docs and source (`docs/`, `framework/`)
- **[V-LOCAL]** verified by running the tools on this Mac today
- **[HW]** needs proof on the MPC Live II itself. I can't run code on your MPC, so nothing tagged [HW] is proven yet
- **[NO]** not possible through the supported route; the closest workable alternative is given

---

## 1. Development environment (Phase 0 items 1–7)

| # | Question | Finding |
|---|---|---|
| 1 | SDK, docs, licence | This repo is the MPC Plugin SDK. It has a header-only C++ framework (`framework/mpc_plugin.h`), DSP helpers (`framework/dsp/`), a build script, a host simulator, a validator and a deploy tool. It is MIT licensed, and the plugins you build with it are yours. It contains no Steinberg SDK and no MPC firmware code. **[V-SDK]** |
| 2 | External audio effects on Live II, OS 3.10.1 | Supported: a stereo effect (2 in / 2 out) loads into insert slots. Live II is a 32-bit ARM product and loads the `arm32` build. Requires OS 3.10.1+ and *Preferences → Enhancements (Beta) → Enable Enhancements* plus *External Plugin Support*. **[V-SDK]** It still has to be seen loading on your unit. **[HW]** |
| 3 | Binary format, toolchain | VST 2.4 binary interface as a Linux `.so`, built with `zig c++` for `arm-linux-gnueabihf` (glibc 2.31, `-mcpu=cortex_a17`) and `aarch64`. C++17, with the C++ runtime linked statically. I built `examples/StereoDelay` today and got valid ARM32 and ARM64 ELF objects; `host_sim test` passed 20/20. **[V-LOCAL]** Desktop VST2 binaries do **not** run on the MPC; the ARM cross-build is mandatory. |
| 4 | Graphics / UI API | **The plugin can't draw anything.** The MPC never opens a plugin editor. The screen is built from JSON skins (`Plugin Skins/TUI.json`, `Q-Links.json`) that bind widgets to parameter indices. Available widgets: film-strip knobs, sliders, buttons, labels, images, separators, menus, knob/numeric overlays, envelopes, XY pad, Meter, Plotter, Path, Halo, Indicator. Layout is absolute (1280×628 per tab), there are 3 built-in fonts, and you can't ship a custom font. **[V-SDK]** |
| 5 | Touch, automation, presets, graphics, drag | Touch: tap / drag on knobs, sliders, buttons, XY pad; double-tap / Enter opens the overlay. **[V-SDK]** There are no raw touch events in plugin code and no drag-and-drop of components. **[NO]** Automation: every parameter can be automatable. **[V-SDK]** Custom images (PNG / JPEG): yes. **[V-SDK]** Factory presets: yes, as built-in programs. User presets: the MPC's own preset save (`.xpl`). **[V-SDK]** |
| 6 | Q-Links | Supported: `Q-Links.json` maps all 16 knobs per tab, in banks of 4 (row or column). **[V-SDK]** |
| 7 | Install and test | Copy `dBerg Beats - VST - <Name>/` into `VST2 Plugins/` on a drive, or push it over the network with `tools/mpc_remote.py`. That needs developer mode (*Preferences → Info*: tap version ×3, serial ×2, firmware ×1). **[V-SDK]** |

### Fixed facts about the MPC host that shape the design [V-SDK]

- The sample rate is fixed at 44.1 kHz. Blocks are 32–512 frames and change per call, with in-place buffers.
- Effects receive **no MIDI**.
- The parameter count is read once at load and can never change.
- Parameter 0 is nudged by the host on every prepare, so it must be harmless: it will be **Output** gain, smoothed.
- Parameter `id`s, order and the plugin `uid` are permanent once anyone saves a project.
- State is an opaque chunk. The framework saves every parameter by `id`, plus any extra data.
- A crash in the plugin crashes the MPC; there is no sandbox. The budget is "a few % of one core" and "well under 15 %" per instance.
- The host reads the plugin's latency at load. The docs do not say whether the MPC compensates for it. **[HW]**

---

## 2. Spec items that collide with the platform — and the closest viable alternative

This is the important section. The spec assumes a free-drawing plugin GUI. The MPC gives you a data-bound widget skin instead. Most features survive; a few change shape.

| Spec item | Status | What we build instead |
|---|---|---|
| **Live FFT spectrum behind the EQ curve** | Partial **[HW]** | The plugin cannot push arrays or draw a curve. The only way to feed live data to the screen is **read-only parameters that the plugin writes** (the documented route for `Meter`). Plan: an FFT in the plugin, folded into **24 log-spaced bands**, shown as 24 vertical `Meter` bars behind the graph. Pre / Post / Pre+Post (Pre+Post doubles to 48 bands, an outline bar inside a filled bar), Fast/Med/Slow and Freeze are plugin-side. Peak Hold uses the skin's `Hold/` modifier. Range is a parameter that changes the dB scaling. The result is a bar analyzer, not a smooth filled curve. |
| **Calculated EQ response curve** | Partial **[HW]** | The response is computed from the filter coefficients at the same 24 frequencies into read-only parameters, drawn as **a dotted line**: a slider "thumb" dot per column. It is visually distinct from the spectrum bars (dots versus bars, different colour). |
| **Drag EQ points on the graph** | Partial **[HW]** | One `XYPad` per band (X → frequency, Y → gain), with only the **selected** band's pad active. A row of band buttons selects the band, using a UI-only `Local` handle. Q is edited with a knob beside the graph. The XY pad is marked "less tested" in the SDK docs, so knob editing of frequency / gain stays available as the fallback. |
| Double-tap to reset a band | **[NO]** as specified | Double-tap is owned by the MPC (it opens the big edit overlay). We use a **Reset** button per band (a momentary parameter). |
| **Drag-and-drop module reordering** | **[NO]** | **◄ / ► move buttons** under each slot of the order strip. The order is stored as one permutation parameter (0–119, so it saves with projects and presets). The strip shows module names through labels whose value text the plugin supplies. A swap does a **~10 ms fade-out → swap → fade-in** on the audio thread. That is click-free with a controlled dip, as the spec allows. |
| Tap a module panel to open its page | **[NO]** | The skin has no "switch tab" action. Navigation uses the **function keys** (OVERVIEW · DUST · LO-FI · SAT · COMP · EQ · MASTER), which is also how every MPC plugin works, so it is familiar. |
| GR meter, I/O meters, correlation meter | Feasible **[HW]** | Read-only parameters plus `Meter` widgets. The comp page also gets a scrolling **GR history trace** (`Plotter`). |
| User presets: Save / Save As / Delete | Feasible via MPC **[V-SDK]** | The MPC's own plugin preset save / browse (`.xpl` files in *Plugin Presets*). The plugin can't open a file browser or keyboard. |
| Rename user preset in-plugin | **[NO]** | There is no text entry for plugin parameters. Rename in the MPC's browser. |
| Factory presets (18) | Feasible **[V-SDK]** | Built-in programs. Each one is a full, explicit parameter list. |
| Modified-preset indicator | Feasible **[HW]** | A read-only "Modified" parameter, set when any value differs from the loaded program, shown by an `Indicator` lamp. |
| Per-module presets | Partial | **Factory module presets**: a "Load" menu per module that rewrites only that module's parameters. **User module slots**: 4 store/recall slots per module, kept in the plugin state, so they live in the project. Sharing user module presets *across* projects would need the plugin to write files to the drive. That is undocumented, so it is deferred until we test whether the plugin folder is writable on the device **[HW]**. |
| Dust "All Layers / Individual" view | Feasible | A UI-only `Local` toggle. It never touches the layer settings, so switching views can't reset anything. |
| Detailed pages with large touch targets | Feasible | Hand-written skin with custom film strips in the "Modern Analog Hybrid" palette. Fonts are limited to Titillium Web, Roboto or Nexa. |
| Fine numeric control | Feasible | The data wheel's fine increment, plus the MPC's numeric keypad overlay ("less tested" **[HW]**). |
| Master dry/wet with latency alignment | Feasible | All latency is internal and **constant**: 2× oversampling uses a linear-phase FIR half-band, and the dry path is delayed to match. The same latency is reported whether oversampling is on or off, so nothing jumps. Target ≤ 0.5 ms. |
| CPU / memory / latency measured on Live II | Needs you **[HW]** | The host simulator measures desktop CPU only. Live II numbers come from the MPC's CPU meter with a fixed test project (see §6). |

**The single make-or-break unknown:** whether the MPC screen redraws a parameter that the plugin changes **by itself** (not through the host). Meters, the analyzer, the EQ curve, the order strip and the modified lamp all depend on it. The SDK docs describe exactly this route for `Meter`, but no example in the repo uses it. **Milestone 1 is a probe build that tests this on your Live II before anything else is built on it.** If it fails, the fallback is a static UI: knobs and switches without live displays. All the DSP is unaffected.

---

## 3. Proposed architecture

```
 in ─► InputGain ─► [ level meter in ] ─► fade/swap gate ─► Slot1 ─► Slot2 ─► Slot3 ─► Slot4 ─► Slot5 ─►
        (smoothed)                         (reorder)        any permutation of DUST · LOFI · SAT · COMP · EQ

      ─► Stereo (width, mono-below) ─► AutoGain ─► Master Mix (vs. latency-aligned dry) ─► Output ─► [meter out]
                                                       ▲
 dry ─────────────── delay = constant internal latency ┘           Dust "Parallel" mode adds its noise here instead
```

- **One module = one class** in `src/modules/*.h` with `prepare / reset / process(L,R,n)`. Each module has its own smoothed bypass crossfade (5–10 ms) and wet/dry mix, so a bypass never clicks.
- **Ordering:** an array of 5 module pointers. When the Order parameter changes, the gate fades out over 64–256 samples, the pointers are swapped, and it fades back in. There is no allocation and no rebuild.
- **Dust** generates in its own buffer and has two placements: **In Chain** (added at its slot, so later stages colour it, e.g. crackle through Lo-Fi) or **Parallel** (added at the output and never processed). It does not degrade the drums: the drum signal passes through untouched apart from the sum.
- **Lo-Fi:** a sample-and-hold resampler with a fractional phase accumulator and jitter, a quantiser with mu-law-ish companding per model, plus model-specific pre / post filters. The models differ in rate, quantiser curve and filter design, not only in labels. The SP-1200 and MPC60 models are labelled "inspired by" with no emulation claim, and the README lists the published specs we used: SP-1200 ~26.04 kHz / 12-bit; MPC60 40 kHz / 12-bit.
- **Saturation:** stages A and B are each a static waveshaper with pre/post tone tilt and a type-specific curve, run at 2× oversampling (switchable). The parallel sum uses equal-power gains plus RMS-matched trim, to avoid a loudness jump.
- **Compression:** feed-forward, log-domain detector, soft knee, sidechain HPF on the detector only, and a stereo link from 0–100 %. The modes differ in detector and envelope:
  - **Glue:** RMS detector, program-dependent release.
  - **Punch:** peak detector, attack floor that lets transients through, 2-stage release.
  - **Smash:** fast peak detector, ratio floor 8:1, fast release, and a default mix of 50 %.
  - **Analog** is an option, not a mode. It adds a mild level-dependent saturation inside the gain cell (≤ 0.5 % THD at 0 dB GR) and a slightly smoothed attack curve. It is an option, not a separate distortion stage.
- **EQ:** six RBJ biquads (TDF-II), with coefficients recomputed only when parameters move, and smoothed by interpolating the parameters rather than the coefficients. HP / LP slopes are 12 / 24 / 48 dB/oct as cascaded sections. EQ Depth (the panel macro) scales all band gains from 0–200 %.
- **Analyzer:** a 512-point real FFT with a Hann window, 50 % overlap and decimated updates (~20–30 Hz). It is amortised across blocks on the audio thread so no single block spikes. Bands are smoothed and folded to 24 log bands, then written to read-only parameters. Off = zero cost.
- **Stereo:** mid/side processing. **Mono Below** high-passes only the *side* signal (LR4, 50–250 Hz). Mid is untouched, so the mono sum is bit-identical and the low end gets no phase shift. Width scales S from 0–200 % with gain compensation.
- **Auto Gain Match:** K-weighted, ~3 s integrated loudness of input versus processed output. The correction slews ≤ 3 dB/s, is clamped to ±12 dB, and holds during silence. It acts **after** comp makeup and **before** the user's Output gain, so your output choice is preserved. It is clearly labelled as separate from comp makeup.
- **Realtime safety:** all buffers are allocated in `prepare()`. No locks or I/O in `process()`. Denormals are flushed by the framework, plus DC-blocked feedback paths. Every filter input is clamped.
- **Parameters:** roughly 115 user parameters and about 55 read-only display parameters (meters, analyzer, curve). The display parameters are marked non-automatable and excluded from presets. Parameter 0 = Output.

## 4. Framework and tools

Only what is already in this repo. There are no new dependencies:

- the SDK framework and `framework/dsp/`
- zig (installed in `.sdk-tools/zigenv`)
- `tools/build.py`
- `.sdk-tools/host_sim`
- `tools/validate.py`
- `tools/mpc_remote.py`
- a hand-written skin under `plugins/DrumLab/skins/`, with film strips and meter images generated by a small Python/PIL script

I'll also add a desktop **DSP test executable** (`tests/`, built natively). It renders the test signals and checks EQ response, compressor GR, aliasing, gain-matching and so on, as numbers. JUCE etc. is not used and not needed (`docs/faq-and-legal.md`).

## 5. MPC Live II limitations that affect this design

1. **CPU:** a 32-bit ARM Cortex-A17-class device. Estimated budget for the full chain at 128-frame blocks:

   | Part | Estimated cost |
   |---|---|
   | EQ | ~1 % |
   | Comp | ~1 % |
   | Sat with 2× oversampling | ~3–4 % |
   | Lo-Fi | <1 % |
   | Dust | <1 % |
   | Analyzer | ~1–2 % |
   | **Total** | **~8–10 %** |

   These are **estimates** to be replaced by measurements. Saturation oversampling is switchable (Off / 2×) as the main CPU lever.
2. **The screen only shows parameters.** Every live display costs parameters, and an analyzer of more than ~24–48 bands is not sensible.
3. **No drag-and-drop, no tab-switch action, no keyboard.** See §2.
4. **The audio thread stack may be 1 MB** and memory is locked, so all buffers live on the heap and are sized in `prepare()`.
5. **Latency compensation by the MPC is unconfirmed.** Internal latency is therefore kept tiny and constant.
6. **Several SDK widgets are marked "less tested"** (Meter, Plotter, XYPad, NumericOverlay). Each one is exercised on hardware in Milestone 1 before the full UI depends on it.

## 6. First working prototype — Milestone 1 ("probe build")

Goal: prove the foundation on your Live II with the smallest possible plugin. These parameter ids are **not** frozen; nothing is promised to users yet.

**Contents**

- Stereo pass-through with Input, Output (param 0) and Bypass, all smoothed.
- I/O peak/RMS meters (read-only parameters → `Meter`).
- A probe page with one of each risky widget:
  - a `Meter` and a `Plotter` driven by a slow test LFO parameter
  - a dotted "curve" of 8 slider thumbs
  - an `XYPad` bound to two parameters
  - a label whose text the plugin changes when you tap ◄ / ► (the order-strip mechanism)
  - a numeric overlay
  - a "Modified" indicator lamp
- One built-in program pair to test program recall.

**Pass criteria**

- On the computer: `build.py` is clean and `host_sim test` has no FAIL. **[V-LOCAL]**
- On the Live II, with you watching the screen **[HW]**:
  1. It loads and passes audio unchanged.
  2. The meters move during playback.
  3. The probe widgets move and redraw.
  4. Tapping ◄ / ► updates the label.
  5. The state survives a project save/reload.
  6. The CPU meter delta is recorded.
  7. No automation lanes are created by the meters.

**Decision after Milestone 1:** pick live-display UI (expected) or static UI, then freeze the parameter list and build Milestones 2–7 as in the spec. Each milestone ends with a build, a host-sim pass, DSP tests and a hardware check before the next one starts.

## 7. Milestones after M1 (unchanged from the spec, with the adjustments above)

| Milestone | Content |
|---|---|
| M2 | EQ, compressor, saturation. Numeric DSP tests (frequency response, GR curves, harmonics, aliasing at 2×). |
| M3 | Lo-Fi models and Dust. Stacking and parallel tests. |
| M4 | Bypass crossfades, reorder gate, stereo, auto gain, latency-aligned master mix. |
| M5 | Full skin: overview, 6 detail pages, analyzer, GR meter, Q-Link maps. |
| M6 | 18 factory presets, module presets / slots, state versioning. |
| M7 | Live II CPU / long-session soak (≥ 2 h playback, 4 instances), package, docs, known limitations. |
