#!/usr/bin/env python3
"""Builds and runs tests/clicks.cpp: a smooth tone through every type while things change, and a look for jumps.

  python tests/clicks.py

It prints, for every module and type, the sharpest bend in the output around each kind of change as so many times
the bend the type makes by itself. Around 1 is smooth; a switch well above that is worth listening to. It is a
measurement to read, not a test that passes or fails. It needs clang++ (LLVM).
"""
import glob
import os
import shutil
import subprocess
import sys

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))


def main():
    clang = shutil.which("clang++") or r"C:\Program Files\LLVM\bin\clang++.exe"
    out = os.path.join(ROOT, "out", "host")
    os.makedirs(out, exist_ok=True)
    exe = os.path.join(out, "clicks.exe" if os.name == "nt" else "clicks")
    sources = sorted(glob.glob(os.path.join(ROOT, "src", "*.cpp"))) + [os.path.join(ROOT, "tests", "clicks.cpp")]
    subprocess.run([clang, "-std=c++17", "-O2", "-DOP1F_HOST", "-D_USE_MATH_DEFINES", "-D_CRT_SECURE_NO_WARNINGS", "-w",
                    "-I", os.path.join(ROOT, "tests", "stub"), "-I", os.path.join(ROOT, "src")] + sources + ["-o", exe], check=True)
    return subprocess.run([exe]).returncode


if __name__ == "__main__":
    sys.exit(main())
