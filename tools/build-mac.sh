#!/bin/bash
# The macOS VST3 (Apple Silicon), and a dmg holding it.
#   tools/build-mac.sh                       ad-hoc: built, not signed
#   SIGN="Developer ID Application: ..." KEYCHAIN=<keychain> NOTARY=<profile> \
#     tools/build-mac.sh                     signed, notarized and stapled
# The binary is signed inside out with the hardened runtime, never --deep.
# The .vst3 is notarized on its own and stapled before it goes in the dmg, so
# it opens offline once copied out; then the dmg is signed and notarized too.
set -euo pipefail
BUILD=${BUILD:-build-mac}
cmake -S . -B "$BUILD" -DCMAKE_BUILD_TYPE=Release -DCMAKE_OSX_ARCHITECTURES=arm64 \
  -DCMAKE_OSX_DEPLOYMENT_TARGET=11.0 -DCMAKE_POLICY_VERSION_MINIMUM=3.5
cmake --build "$BUILD" --target Mycelium_VST3 mycelium_render -j8
VER=$(sed -n 's/^project(Mycelium VERSION \(.*\))$/\1/p' CMakeLists.txt)
STAGE="$BUILD/dist"
rm -rf "$STAGE" && mkdir -p "$STAGE"
cp -R "$BUILD/Mycelium_artefacts/Release/VST3/Mycelium.vst3" "$STAGE/"
VST="$STAGE/Mycelium.vst3"
KC=(${KEYCHAIN:+--keychain "$KEYCHAIN"})
if [ -n "${SIGN:-}" ]; then
  codesign --force --timestamp --options runtime --sign "$SIGN" "${KC[@]}" \
    "$VST/Contents/MacOS/Mycelium"
  codesign --force --timestamp --options runtime --sign "$SIGN" "${KC[@]}" "$VST"
  codesign --verify --strict --verbose=2 "$VST"
  if [ -n "${NOTARY:-}" ]; then
    ditto -c -k --keepParent "$VST" "$BUILD/Mycelium-vst3.zip"
    xcrun notarytool submit "$BUILD/Mycelium-vst3.zip" --keychain-profile "$NOTARY" "${KC[@]}" --wait
    xcrun stapler staple "$VST"
  fi
fi
cat > "$STAGE/README.txt" <<TXT
Mycelium $VER -- the VST3 that plays mycelium's Ableton exports.

Copy Mycelium.vst3 into ~/Library/Audio/Plug-Ins/VST3 (for you) or
/Library/Audio/Plug-Ins/VST3 (for everyone), then in Live's Settings, under
Plug-Ins, turn on "Use VST3 Plug-in System Folders" and rescan.

Mycelium is a fork of PluginCollider (GPL-3); its source is published with it.
TXT
DMG="$BUILD/Mycelium-$VER-macos-arm64.dmg"
hdiutil create -volname "Mycelium $VER" -srcfolder "$STAGE" -ov -format UDZO "$DMG"
if [ -n "${SIGN:-}" ]; then
  codesign --force --timestamp --sign "$SIGN" "${KC[@]}" "$DMG"
  if [ -n "${NOTARY:-}" ]; then
    xcrun notarytool submit "$DMG" --keychain-profile "$NOTARY" "${KC[@]}" --wait
    xcrun stapler staple "$DMG"
  fi
fi
echo "$DMG"
