#!/bin/bash
# The Windows VST3, cross-compiled on Linux with MSVC under Wine (msvc-wine),
# and its installer when Inno Setup is installed in the same Wine prefix.
#   MSVC=~/.local/opt/msvc WINE=<wine bin dir> tools/build-win.sh [build dir]
# Needs ninja on PATH and a no-op `attrib` (JUCE's post-build step). The MSVC
# runtime is linked statically: the plug-in needs no redistributable.
set -eu
MSVC=${MSVC:-$HOME/.local/opt/msvc}
BUILD=${1:-build-win}
export PATH="$MSVC/bin/x64:${WINE:+$WINE:}$PATH"
export WINEPREFIX=${WINEPREFIX:-$HOME/.wine-msvc} WINEDEBUG=-all CC=cl CXX=cl
cmake -G Ninja -S . -B "$BUILD" -DCMAKE_SYSTEM_NAME=Windows -DCMAKE_BUILD_TYPE=Release
cmake --build "$BUILD" --target Mycelium_VST3
VST="$BUILD/Mycelium_artefacts/Release/VST3/Mycelium.vst3"
echo "$VST"
ISCC="$WINEPREFIX/drive_c/InnoSetup/ISCC.exe"
if [ -f "$ISCC" ]; then
  VER=$(sed -n 's/^project(Mycelium VERSION \(.*\))$/\1/p' CMakeLists.txt)
  win() { printf 'Z:%s\n' "$(realpath "$1" | sed 's|/|\\|g')"; }
  wine "$ISCC" /Q "/DVersion=$VER" "/DVst3=$(win "$VST")" "/DLicense=$(win LICENSE)" \
    "/O$(win "$BUILD")" "$(win assets/installers/windows/mycelium.iss)"
  echo "$BUILD/Mycelium-$VER-win-x64-setup.exe"
fi
