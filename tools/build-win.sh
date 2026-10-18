#!/bin/sh
# The Windows VST3, cross-compiled on Linux with MSVC under Wine (msvc-wine).
#   MSVC=~/.local/opt/msvc WINE=<wine bin dir> tools/build-win.sh [build dir]
# Needs ninja on PATH and a no-op `attrib` (JUCE's post-build step).
set -eu
MSVC=${MSVC:-$HOME/.local/opt/msvc}
BUILD=${1:-build-win}
export PATH="$MSVC/bin/x64:${WINE:+$WINE:}$PATH"
export WINEPREFIX=${WINEPREFIX:-$HOME/.wine-msvc} WINEDEBUG=-all CC=cl CXX=cl
cmake -G Ninja -S . -B "$BUILD" -DCMAKE_SYSTEM_NAME=Windows -DCMAKE_BUILD_TYPE=Release
cmake --build "$BUILD" --target Mycelium_VST3
echo "$BUILD/Mycelium_artefacts/Release/VST3/Mycelium.vst3"
