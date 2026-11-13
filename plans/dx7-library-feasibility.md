# DX7 patch library on MPC standalone: feasibility assessment

Date: 2026-11-13. Target: MPC Live II, MPC OS 3.10.1, this SDK (`origin` = fork of `inmusic-software/mpc-plugin-builder-sdk`; `framework/`, `docs/` and `schemas/` are identical to `upstream/main`, and only `tools/host-sim/host_sim.cpp` differs slightly).

No code was written. Each statement is tagged:

- **[V-SDK]**: documented or implemented in this SDK (path:line given)
- **[POSIX]**: not an SDK feature, but ordinary Linux/C++ that nothing in the SDK forbids. It will probably work, but nothing in the repo demonstrates it.
- **[HW]**: only a test on the Live II can settle it
- **[NO]**: not available through the SDK

---

## The facts everything below depends on

| # | Fact | Source |
|---|---|---|
| F1 | The plugin runs **inside the MPC process with no sandbox**. A crash or busy loop takes down the MPC. | `docs/host-contract.md:23` [V-SDK] |
| F2 | The only documented file location is the plugin's own folder. `mpc::pluginFolder()`, `contentFolder()`, `contentPath()`, `readFile()` and `readTextFile()` find it by locating the `.so` on disk. The SDK has **no** directory listing, file-write, file-picker or "user folder" API. | `framework/mpc_resources.h:1-31, 164-206` [V-SDK] |
| F3 | Don't hard-code absolute paths. The working directory is only valid during creation. | `AGENTS.md` (Hard rules), `docs/host-contract.md:87` [V-SDK] |
| F4 | Drives are mounted under `/media/<name>` (internal storage is named `az01-internal-sd…`) or `/nvme`. Removable drives may be **read-only** or **noexec**. This comes from the deploy tool. It is not a plugin API. | `tools/mpc_remote.py:61, 722-724, 767, 1180-1185, 1290-1292` [V-SDK, tooling only] |
| F5 | The plugin may link `libpthread`, `libdl` and `librt`. Threads are allowed but must not touch audio state without synchronisation. No example in the repo spawns a thread. | `docs/building.md:79`, `docs/host-contract.md:88` [V-SDK] |
| F6 | `process()` must not allocate, lock, log or do file I/O. File loading belongs in the constructor, `prepare()`, `loadExtraState()` or "a worker you own". | `framework/mpc_plugin.h:11-17`, `framework/mpc_resources.h:27-29`, `docs/host-contract.md:20` [V-SDK] |
| F7 | The MPC **never opens a plugin editor**, so the plugin draws nothing. The screen is built from JSON skins whose widgets bind to float parameters (0..1). | `docs/host-contract.md:81-83`, `docs/ui-reference.md:1455-1475` [V-SDK] |
| F8 | The parameter count is read once and never changes. The program count is fixed when the effect is created. | `docs/host-contract.md:56`, `framework/mpc_plugin.h:795-796` [V-SDK] |
| F9 | State is an opaque chunk saved in the project and in presets. Chunks **up to 128 MB** are accepted. The framework stores parameters by id plus a free-form `saveExtraState` blob. | `docs/host-contract.md:67-71`, `framework/mpc_plugin.h:355-356, 486-544` [V-SDK] |
| F10 | The Live II loads the **32-bit ARM** build (Cortex-A17). Plan for "a few percent of one core per instance". | `docs/building.md:39`, `docs/dsp-cookbook.md:10, 47-53` [V-SDK] |

---

## 1. Filesystem access

**Reading outside the plugin folder: probably yes, but undocumented. [POSIX] + [HW]**
- Nothing sandboxes the plugin (F1), so `fopen("/media/<drive>/DX7 Library/…")` should behave as it does for any code in the MPC process. The SDK doesn't document or test this. It only documents `Content/` (F2).
- You can reach a user folder **without hard-coding a path**. `pluginFolder()` returns `<drive>/VST2 Plugins/<Manufacturer> - VST - <Name>` (`docs/plugin-folder-format.md:48-54`). Two parents up is the drive root, so `<drive root>/DX7 Library/` follows from that. This only finds the library on the **same drive as the plugin**.
- Reading other drives would mean enumerating `/media/*` (F4). That path layout comes from the deploy tool, not from a plugin contract, and it is the kind of hard-coded path AGENTS.md forbids. **[HW]** It may also change between OS versions.

**Restrictions:**
- Read-only or noexec mounts (F4) don't affect *reading* `.syx` files. They do affect writing (§3).
- Which user the MPC process runs as, and its file permissions: **unverified**.

## 2. Directory scanning

- **Recursive scanning (`opendir`/`readdir`, or `std::filesystem`): [POSIX], not provided by the SDK.** No header or example lists a directory. `std::filesystem` should be available because the C++ runtime is linked statically (`docs/plugin-folder-format.md:116`), but no code in the repo uses it. **[HW]**
- **Building and holding an index (bank names, patch names, paths): yes.** Ordinary heap memory built off the audio thread (F6). No SDK limit applies.
- **Detecting added or removed banks:** no SDK notification exists. The only practical method is rescanning when the plugin is created or when the user presses a "Rescan" control. `inotify` is Linux and might work **[POSIX][HW]**, but it is overkill and untested on the MPC.
- **Cost:** opening thousands of small files on an SD card or USB stick can take seconds. Doing that in the constructor would freeze the MPC's UI thread while the plugin loads (lifecycle calls are on the UI thread, `docs/host-contract.md:21`). It would also be repeated **for every instance** of the plugin on every track. A scan of that size needs a background thread (F5). Nothing in the repo shows that pattern working on the MPC. **[HW]**

## 3. Persistent storage (cache or database across restarts)

- **Writing files: not documented anywhere in the SDK.** There is no write helper. No doc says where a plugin may write. Nothing forbids writing either. **[POSIX][HW]**
- Candidate location: the plugin's own folder, e.g. `Content/cache.bin`. Risks:
  - the drive may be read-only (F4);
  - the MPC watches `VST2 Plugins` (`docs/plugin-folder-format.md:54`), and whether writing there triggers a rescan is **unverified**;
  - writing from two plugin instances at once needs care;
  - a plugin update replaces the folder and wipes the cache.
- **Persistence that is documented:** the **project chunk** (F9). It is saved with the project and the MPC's own `.xpl` user presets (`docs/presets.md:14-35`). It is per-project, not a global library database.
- **Verdict:** a global, writable library database is **unsupported** and would be **[HW]** guesswork. Read-only data shipped in `Content/` is fully supported.

## 4. Patch loading

- **Opening and parsing a `.syx` file: yes.** `mpc::readFile()` (`framework/mpc_resources.h:186-198`) reads a whole file into a vector. Parsing a 4104-byte 32-voice bulk dump (or a 163-byte single voice) and checking its checksum is a few dozen lines of plain C++. Call it from the UI thread or a worker, **never `process()`** (F6). **[V-SDK]** for files in `Content/`, **[POSIX]** for files elsewhere.
- **Switching patches while running: yes, with the documented pattern.** Parameter writes and state loads can arrive from the UI thread while `process()` runs (`docs/host-contract.md:21`). The documented technique is to stage new data and swap it in from `reset()` on the audio thread (`framework/mpc_plugin.h:11-16`, `docs/dsp-cookbook.md:57-60, 225-237`). A DX7 voice is 155 bytes, so the swap is a pointer or index exchange. Pre-allocate the voice table up front. Don't allocate on a patch change from the audio thread. **[V-SDK]**
- **MIDI SysEx as a loading route:** the host delivers SysEx to instruments (`docs/host-contract.md:48`), but the framework **drops** it. `internalAddMidi` keeps only `kVstMidiType` (`framework/mpc_plugin.h:429`), and `MidiEvent` holds 3 bytes (`:121-125`). The MPC also has no way to play a `.syx` file into a track. Not useful here.

## 5. Plugin interface

What the skin system gives you (all from `docs/ui-reference.md`):

| Requirement | Status |
|---|---|
| Custom touch layout, two columns (banks left, patches right) | **Layout yes [V-SDK]**: absolute positioning, labels, buttons, images (§6.1-6.6). **Dynamic rows: indirect only**, see below. |
| Native file browser for plugins | **[NO]**. The action handlers are only `Q-Link`, `Show Overlay`, `Toggle Switch` and `Focus Lost` (`:491-517`). |
| Scrolling list of dynamic names | **[NO] as a widget.** `MenuOverlay` lists only `replacementStrings`, which are static text in the skin (`:1178-1199`, `:312-340`). `ComboBox` is empty for VST parameters (`:1060-1081`). |
| Searching by typed name | **[NO]**. `TextEditOverlay` only works for text-valued handles, "which third-party VST parameters are not" (`:1201-1214`). |
| Favorites | No widget or storage for it. You could store a per-project favourites list in the state chunk (F9). A global favourites list would need file writing (§3, unsupported). |

**How a browser can be built anyway:**
- A **Bank** parameter and a **Patch** parameter, each an `Int`. `formatValue()` (`framework/mpc_plugin.h:358`) returns the bank or patch *name* as the value text. Without a `replacementStrings` entry, the MPC shows the plugin's own display string (`docs/ui-reference.md:336-339`). This is the standard, documented path. **[V-SDK]**
- **Catch:** the data wheel only steps evenly when a parameter is listed in `replacementStrings`, which replaces the plugin's text (`docs/host-contract.md:59`, `docs/ui-reference.md:321-326`). A dynamic-name selector therefore relies on the wheel's default increment on a plain parameter. That increment is **unverified [HW]**. The fallback is **◄ / ►** buttons on momentary parameters (`ResetOnGestureEnd/`, `docs/ui-reference.md:1504`).
- A **visible list** (for example 8 rows of patch names on the right): 8 read-only "row" parameters whose names or value text the plugin changes, plus a scroll parameter. After a scroll the plugin calls `requestDisplayUpdate()`, which "re-reads names and display text and rebuilds the plugin's UI page" (`docs/host-contract.md:58`, `framework/mpc_plugin.h:395`). That call is **[V-SDK]**. Whether the rebuild is fast, flicker-free and keeps focus is **[HW]**. This is the same open question as the Drum Lab probe (`plans/drum-lab-feasibility.md:71`), and that probe hasn't been run on the Live II yet.
- **The MPC's own program list:** the host lists the plugin's programs by name (`docs/host-contract.md:62-65`, `docs/presets.md:5`). It is a native scrolling list you get for free.
  - Limits: names max 24 chars (`framework/mpc_vst2_abi.h:237`); the count is fixed at creation (F8); the host reads every name at load.
  - `setProgram` is **not virtual** (`framework/mpc_plugin.h:554`). Programs only work out of the box if a DX7 voice *is* parameters. Otherwise the framework needs a small change.
  - How the MPC presents hundreds or thousands of programs, and how long that takes at load: **[HW]**.

## 6. Project recall

**Yes, fully supported and testable on the computer. [V-SDK]**
- `saveExtraState()` and `loadExtraState()` (`framework/mpc_plugin.h:355-356`) can store the **full 155-byte voice**, its name and the bank/patch it came from (for display only). That is ~200 bytes, far below the 128 MB limit (F9).
- On load, the voice comes from the chunk, not from the file. A moved or deleted `.syx` doesn't matter.
- Use the staging pattern for the swap (`docs/dsp-cookbook.md:225-237`). `host_sim test` already round-trips the state chunk.
- A Bank/Patch *index* alone is **not** enough. Indices shift when the library changes. Store the voice bytes.
- `.xpl` user presets carry the same chunk (`docs/presets.md:30`), so MPC-saved presets also keep the actual sound.

## 7. Performance

- **Memory: negligible.** A packed voice is 128 bytes. 10,000 patches is about 1.3 MB of voice data, plus ~10 B per name and the bank metadata. One caveat: "the MPC locks its memory and checks free memory before loading a plugin" (`docs/host-contract.md:90`), so allocate the index once at load and don't keep growing it.
- **CPU: the index costs nothing during playback.** Only the active voice's parameters reach the engine. Indexing metadata while loading one voice is the natural design.
- **The real CPU risk is the FM engine on the Cortex-A17 (F10). [HW]** 6 operators × N voices of polyphony is the cost that matters. Profile with `host_sim` (multiply desktop timing by ~15-25, `docs/dsp-cookbook.md:53`) and cap polyphony.
- **Scanning without interrupting audio:** the audio thread is never at risk if `process()` only reads pre-built data (F6). The risk is the **UI thread**: a long scan in the constructor stalls plugin loading and the MPC's screen. A scan must run on its own thread and hand over a finished index atomically (F5). No SDK example shows this. **[HW]**
- **Engine licence (AGENTS.md "Nothing proprietary"):** Dexed is **GPL-3.0**, so a plugin containing it must be GPL-3.0. Dexed's core, *music-synthesizer-for-android* (msfa), is **Apache-2.0**. Neither is in this repo. Record the choice in the project README.

---

## Options compared

| | Feasibility | Reliability | Dev complexity | Resource use |
|---|---|---|---|---|
| **C. Convert on the Mac → consolidated library in `Content/`** | **High.** Every piece is [V-SDK]. | **High.** No device-side scanning, no writes, nothing undocumented. | **Low-medium.** A Python converter plus a simple reader. | **Lowest.** One file read at load. |
| **B. Bank browser over one designated folder** | Medium. Reading outside `Content/` is [POSIX][HW]. | Medium. Load time grows with folder size, every instance rescans, no index. | Medium. Needs a worker thread to stay responsive. | Low-medium. |
| **D. MPC program list as the browser** (variant of C) | Medium. Needs a framework change, and list behaviour is [HW]. | Unknown until tested. | Medium. | Low. |
| **A. Full library: scan, global search, favorites, persistent index** | **Low.** No text input, no dynamic list widget, no documented write location. | Low. Several [NO] and [HW] items. | High. | Highest. Recursive scans on SD/USB. |

## Recommendation: Option C, with the on-device parts kept to documented features

1. **Mac-side converter** (Python, in `plugins/<Name>/tools/`):
   - walk your Dexed library;
   - validate checksums;
   - drop duplicate voices (hash the 128 packed bytes);
   - keep your folder names as **categories** (Factory Banks, Electric Pianos, Bass, Custom);
   - write one compact file, e.g. `Content/library.bin`: a header, a category table, a bank table, then 128-byte packed voices with their names.

   Search, favorites and curation all happen on the Mac, where they are easy. A "Favorites" bank is just another category the converter writes.
2. **Plugin:**
   - reads `library.bin` once in the constructor with `mpc::readFile(mpc::contentPath(...))` (thousands of patches load in milliseconds);
   - exposes **Category / Bank / Patch** selectors whose value text shows the real names;
   - adds **◄ / ►** buttons in case the data wheel steps unevenly;
   - stores the **full current voice in the state chunk**, so projects never depend on the library file.
3. **Updating the library:** re-run the converter and copy the plugin folder over again by hand or with `tools/mpc_remote.py` (it writes only inside `VST2 Plugins`, where `Content/` lives). No rebuild of the `.so` is needed.
4. **Hardware probe first**, before the engine work. It should answer:
   - (a) the data-wheel stepping on a plain Int parameter;
   - (b) whether a `requestDisplayUpdate()` page rebuild is usable for an 8-row patch list;
   - (c) how the MPC presents 100+ programs (decides whether option D is worth adding);
   - (d) whether `fopen` of a file at `<drive root>/DX7 Library/` works (decides whether B is worth adding later);
   - (e) the FM engine's CPU at 8 and 16 voices.
5. **Optional later:** an "Import from `<drive>/DX7 Library`" mode (Option B), behind a manual Rescan button and run on a worker thread, *if* probe item (d) passes. It would read only; the cache stays in memory.
