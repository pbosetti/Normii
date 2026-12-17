"""Normii's version: the latest vX.Y.Z git tag reachable from HEAD, without the v; 0.0.1 if none.

  python3 version.py            prints it, e.g. 0.6.1 (build.sh, for the app);
  python3 version.py --defines  prints the firmware's compiler flags (arduino-cli builds).

As a PlatformIO extra script (NessoLowPower/platformio.ini) it defines the same macros:
NORMII_VERSION_MAJOR, _MINOR and _PATCH (see NessoFirmware/version.h).
"""
import re
import subprocess
import sys


def version():
    try:
        tag = subprocess.run(
            ["git", "describe", "--tags", "--abbrev=0", "--match", "v[0-9]*.[0-9]*.[0-9]*"],
            capture_output=True, text=True).stdout.strip()
    except OSError:  # no git
        tag = ""
    m = re.fullmatch(r"v(\d+)\.(\d+)\.(\d+)", tag)
    return m.groups() if m else ("0", "0", "1")


def defines():
    return [(f"NORMII_VERSION_{part}", n) for part, n in zip(("MAJOR", "MINOR", "PATCH"), version())]


try:
    Import("env")  # noqa: F821 (PlatformIO runs this file with SCons' Import)
except NameError:
    if "--defines" in sys.argv:
        print(" ".join(f"-D{name}={n}" for name, n in defines()))
    else:
        print(".".join(version()))
else:
    env.Append(CPPDEFINES=defines())  # noqa: F821
