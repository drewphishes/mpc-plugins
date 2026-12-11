# dBerg desktop plugins

Desktop (VST3 / AU / standalone) versions of the dBerg Beats MPC plugins. The sound code is the
exact same C++ that runs on the MPC: it is compiled straight from `../plugins/<Name>/src/`, and the
artwork comes from `../plugins/<Name>/assets/`. Only the plugin wrapper
(`common/MpcBridge.h`) and the editor (`common/DbergEditor.h`) are desktop-specific.

Built with JUCE 8 (free Starter licence) and the MPC Plugin SDK framework (MIT, `../framework`).

## Plugins

- **Dust Shot** 1.4.0: sampler model, bits, rate, drive, room reverb, swirl, tone. 21 presets.

## Builds

GitHub builds Mac (Apple Silicon + Intel) and Windows on every push that touches `desktop/`,
`plugins/` or `framework/` (workflow `.github/workflows/desktop.yml`), and runs the headless
test on the Mac. Download from the run's **Artifacts**.

To build on a Mac yourself (Xcode + `brew install cmake`), from this folder:

    cmake -S . -B build -G Xcode -DCMAKE_OSX_ARCHITECTURES="arm64;x86_64"
    cmake --build build --config Release --target DustShot_VST3 DustShot_AU

## Install

- **Mac:** copy `Dust Shot.vst3` to `~/Library/Audio/Plug-Ins/VST3/` and
  `Dust Shot.component` to `~/Library/Audio/Plug-Ins/Components/`. The plugins are not
  signed by Apple, so macOS may block them the first time; in Terminal run
  `xattr -dr com.apple.quarantine ~/Library/Audio/Plug-Ins/VST3/"Dust Shot.vst3" ~/Library/Audio/Plug-Ins/Components/"Dust Shot.component"`
  then rescan plugins in your DAW.
- **Windows:** copy `Dust Shot.vst3` to `C:\Program Files\Common Files\VST3\`.

## Using it

Drag knobs up/down (hold Shift for fine moves), double-click to reset. Click Model or Room
for a list. Drag the faders. Presets: the arrows or click the preset name. The window can be
resized from the bottom-right corner.
