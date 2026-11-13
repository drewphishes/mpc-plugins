#!/bin/bash
# Builds and runs Drum Lab's behaviour tests against the native build.
# Run from anywhere:  bash "plugins/Drum Lab/tests/run_tests.sh"
# Needs a native build first:  python3 tools/build.py "plugins/Drum Lab"   (or --target native)
set -euo pipefail

HERE="$(cd "$(dirname "$0")" && pwd)"
PROJECT="$(dirname "$HERE")"
SDK="$(dirname "$(dirname "$PROJECT")")"
BUILD="$PROJECT/build"

LIB="$(ls "$BUILD"/native/drum-lab.* 2>/dev/null | head -1 || true)"
if [ -z "$LIB" ]; then
    echo "No native build in $BUILD/native. Run: python3 tools/build.py \"plugins/Drum Lab\" --target native" >&2
    exit 2
fi

# Same compiler as tools/build.py: zig from PATH, $ZIG, or the SDK's own copy.
ZIG="${ZIG:-$(command -v zig || true)}"
if [ -z "$ZIG" ]; then
    ZIG="$(find "$SDK/.sdk-tools/zigenv" -name zig -type f 2>/dev/null | head -1 || true)"
fi
if [ -n "$ZIG" ]; then
    CXX=("$ZIG" c++)
else
    CXX=(c++)
fi

"${CXX[@]}" -std=c++17 -O2 -Wall -I"$SDK/framework" "$HERE/plugin_test.cpp" -o "$BUILD/plugin_test"
"$BUILD/plugin_test" "$LIB"
