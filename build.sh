#!/bin/sh
# Builds Normii.app and the NorwiiKit command-line tools in Release mode.
set -eu
cd "$(dirname "$0")"

# xcodebuild needs full Xcode, not the Command Line Tools.
export DEVELOPER_DIR="${DEVELOPER_DIR:-/Applications/Xcode.app/Contents/Developer}"

xcodebuild -project Normii.xcodeproj -scheme Normii -configuration Release \
  -derivedDataPath build build
swift build --package-path NorwiiKit -c release

echo "App:   build/Build/Products/Release/Normii.app"
echo "Tools: $(swift build --package-path NorwiiKit -c release --show-bin-path)"
