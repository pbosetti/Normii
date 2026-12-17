#!/usr/bin/env python3
"""Exports the boot splash from its VectorCraft design, at 1 px per point (135 x 240):

- splash.png: the design with every h.* group hidden (the background);
- help_1.png, help_2.png, ...: each h.* group alone, in layer order (top first).

The firmware shows the background and cycles the help frames over it. Then run
`swift make_icons.swift`, which writes splash.h. Needs vectorcraft-cli; the PNGs are
committed, so building the firmware does not.

Usage, from NessoFirmware/: python3 make_splash.py ["../docs/Nesso N1 no help.vectorcraft"]
"""
import glob
import json
import os
import subprocess
import sys

src = sys.argv[1] if len(sys.argv) > 1 else "../docs/Nesso N1 no help.vectorcraft"


def run(*args):
    out = subprocess.run(["vectorcraft-cli", "run", "--in", src, *args],
                         check=True, capture_output=True, text=True).stdout
    return [json.loads(line) for line in out.splitlines() if line.strip()]


tree = run("--cmd", "document.inspect", "--params", '{"depth": 2}')[-1]["result"]
top = [c for layer in tree["layers"] for c in layer.get("children", [])]
helps = [c["id"] for c in top if c["name"].startswith("h.")]
if not helps:
    sys.exit(f"{src}: no top-level h.* groups")


def export(visible, png):
    hidden = [c["id"] for c in top if c["id"] not in visible]
    cmds = ["--cmd", "object.setProps", "--params", json.dumps({"ids": visible, "visible": True})]
    if hidden:
        cmds += ["--cmd", "object.setProps", "--params",
                 json.dumps({"ids": hidden, "visible": False})]
    run(*cmds, "--export", png, "--scale", "1")  # the document itself is not saved


for old in glob.glob("help_*.png"):
    os.remove(old)
export([c["id"] for c in top if c["id"] not in helps], "splash.png")
for i, h in enumerate(helps, 1):
    export([h], f"help_{i}.png")
print(f"splash.png and {len(helps)} help frames from {src}")
