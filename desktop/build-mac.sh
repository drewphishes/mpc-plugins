#!/bin/bash
# Build the dBerg Beats desktop plugins on this Mac and install them for your DAW.
#
#   cd ~/path/to/mpc-plugins && ./desktop/build-mac.sh
#
# First run: downloads JUCE and CMake (a few minutes). Later runs only rebuild what changed.
# Needs Apple's Command Line Tools (the script asks macOS to install them if missing).
set -euo pipefail

HERE="$(cd "$(dirname "$0")" && pwd)"
BUILD="$HERE/build-mac"
TOOLS="$HERE/.mac-tools"

# 1. Apple's compilers
if ! xcode-select -p >/dev/null 2>&1; then
  echo "Installing Apple's Command Line Tools: click Install in the window that opens,"
  echo "wait for it to finish, then run this script again."
  xcode-select --install || true
  exit 1
fi

# 2. CMake (kept inside this folder, nothing installed system-wide)
if command -v cmake >/dev/null 2>&1; then
  CMAKE=cmake
else
  if [ ! -x "$TOOLS/bin/cmake" ]; then
    echo "Getting CMake (one time)..."
    python3 -m venv "$TOOLS"
    "$TOOLS/bin/pip" install --quiet --upgrade pip cmake ninja
  fi
  CMAKE="$TOOLS/bin/cmake"
  export PATH="$TOOLS/bin:$PATH"
fi

# 3. Build (this Mac's own chip only: faster than a universal build)
GEN=()
command -v ninja >/dev/null 2>&1 && GEN=(-G Ninja)
"$CMAKE" -S "$HERE" -B "$BUILD" "${GEN[@]}" -DCMAKE_BUILD_TYPE=Release -DCMAKE_OSX_ARCHITECTURES="$(uname -m)"
"$CMAKE" --build "$BUILD" --config Release --parallel --target DustShot_VST3 DustShot_AU

# 4. Install
ART="$BUILD/plugins/DustShot/DustShot_artefacts/Release"
VST3_DIR="$HOME/Library/Audio/Plug-Ins/VST3"
AU_DIR="$HOME/Library/Audio/Plug-Ins/Components"
mkdir -p "$VST3_DIR" "$AU_DIR"
rm -rf "$VST3_DIR/Dust Shot.vst3" "$AU_DIR/Dust Shot.component"
cp -R "$ART/VST3/Dust Shot.vst3" "$VST3_DIR/"
cp -R "$ART/AU/Dust Shot.component" "$AU_DIR/"
killall -9 AudioComponentRegistrar >/dev/null 2>&1 || true   # make Logic notice the new AU

echo
echo "Done. Installed:"
echo "  $VST3_DIR/Dust Shot.vst3"
echo "  $AU_DIR/Dust Shot.component"
echo "Rescan plugins in your DAW (Logic: it checks new AUs on launch)."
