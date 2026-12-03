#!/bin/sh
# Builds Normii.app and the NorwiiKit command-line tools in Release mode.
# Extra arguments are passed to xcodebuild as build settings, e.g. CODE_SIGN_IDENTITY=-
set -eu
cd "$(dirname "$0")"

# xcodebuild needs full Xcode, not the Command Line Tools.
export DEVELOPER_DIR="${DEVELOPER_DIR:-/Applications/Xcode.app/Contents/Developer}"

# Bundle the Nesso firmware only if its two tools are installed; the app builds either way.
if command -v arduino-cli >/dev/null && command -v espflash >/dev/null; then
  mkdir -p Normii/Firmware
  arduino-cli compile --fqbn esp32:esp32:arduino_nesso_n1 --export-binaries \
    --output-dir build/nesso NessoFirmware
  cp build/nesso/*.merged.bin Normii/Firmware/nesso.bin
  # install replaces the read-only copy a previous run left there.
  install -m 755 "$(command -v espflash)" Normii/Firmware/espflash
else
  echo "Nesso firmware not bundled: arduino-cli and espflash must both be on PATH"
fi

xcodebuild -project Normii.xcodeproj -scheme Normii -configuration Release \
  -derivedDataPath build build "$@"
swift build --package-path NorwiiKit -c release

echo "App:   build/Products/Release/Normii.app"
echo "Tools: $(swift build --package-path NorwiiKit -c release --show-bin-path)"
