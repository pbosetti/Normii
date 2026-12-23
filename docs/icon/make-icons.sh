#!/bin/sh
# Regenerates the app icons from the SVGs in this folder: the macOS AppIcon set and windows/src/normii.ico.
# Needs rsvg-convert (brew install librsvg) and python3.
set -eu
cd "$(dirname "$0")"

set_dir=../../Normii/Assets.xcassets/AppIcon.appiconset
for s in 16 32 64 128 256 512 1024; do
  rsvg-convert -w $s -h $s normii-macos.svg -o "$set_dir/icon_$s.png"
done

tmp=$(mktemp -d)
for s in 16 24 32 48 64 128 256; do
  rsvg-convert -w $s -h $s normii.svg -o "$tmp/$s.png"
done
# An .ico is a directory of images; Windows Vista and later read PNG entries directly.
python3 - "$tmp" ../../windows/src/normii.ico <<'PY'
import pathlib, struct, sys
pngs = sorted(pathlib.Path(sys.argv[1]).glob("*.png"), key=lambda p: int(p.stem))
data = [p.read_bytes() for p in pngs]
out = struct.pack("<HHH", 0, 1, len(data))
offset = 6 + 16 * len(data)
for p, d in zip(pngs, data):
    s = int(p.stem) % 256  # 0 means 256
    out += struct.pack("<BBBBHHII", s, s, 0, 0, 1, 32, len(d), offset)
    offset += len(d)
pathlib.Path(sys.argv[2]).write_bytes(out + b"".join(data))
PY
rm -r "$tmp"
