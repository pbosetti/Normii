#!/bin/sh
# Builds Normii.app and the NorwiiKit command-line tools in Release mode.
# Extra arguments are passed to xcodebuild as build settings, e.g. CODE_SIGN_IDENTITY=-
set -eu
cd "$(dirname "$0")"

# xcodebuild needs full Xcode, not the Command Line Tools.
export DEVELOPER_DIR="${DEVELOPER_DIR:-/Applications/Xcode.app/Contents/Developer}"

# The Nesso firmware: the low-power build with PlatformIO (NessoLowPower/), else the stock-core
# build with arduino-cli, which works the same but draws far more current while connected.
# With neither, an image already in Normii/Firmware is bundled (release CI puts one there).
# The app bundles the firmware only with espflash, which installs it; it builds either way.
if command -v espflash >/dev/null; then
  mkdir -p Normii/Firmware
  if command -v pio >/dev/null; then
    pio run -d NessoLowPower
    cp NessoLowPower/.pio/build/nesso/firmware.factory.bin Normii/Firmware/nesso.bin
  elif command -v arduino-cli >/dev/null; then
    echo "Nesso firmware: stock core, no light sleep (install PlatformIO for the low-power build)"
    arduino-cli compile --fqbn esp32:esp32:arduino_nesso_n1 --export-binaries \
      --build-property "compiler.cpp.extra_flags=$(python3 version.py --defines)" \
      --output-dir build/nesso NessoFirmware
    cp build/nesso/*.merged.bin Normii/Firmware/nesso.bin
  fi
fi
if command -v espflash >/dev/null && [ -f Normii/Firmware/nesso.bin ]; then
  # install replaces the read-only copy a previous run left there.
  install -m 755 "$(command -v espflash)" Normii/Firmware/espflash
else
  echo "Nesso firmware not bundled: needs espflash, and PlatformIO or arduino-cli"
fi

# The version is the latest vX.Y.Z git tag (version.py); an argument can still override it.
xcodebuild -project Normii.xcodeproj -scheme Normii -configuration Release \
  -derivedDataPath build build MARKETING_VERSION="$(python3 version.py)" "$@"
swift build --package-path NorwiiKit -c release

echo "App:   build/Products/Release/Normii.app"
echo "Tools: $(swift build --package-path NorwiiKit -c release --show-bin-path)"
