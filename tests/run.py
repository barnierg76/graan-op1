#!/usr/bin/env python3
"""Bouwt en draait de pc-test: de bronnen van het pack met clang op de pc, en tests/host_test.cpp eromheen.

  python tests/run.py [--open-field <checkout>] [--render <map>] [--only 32|64]

De test draait twee keer:
  32 bits  met de echte header van de base uit open-field, die op wijzers van 32 bits rekent zoals het apparaat.
           Een overloop in de rekenkunde of een index buiten een tabel stopt de test (UBSan in de vorm die stopt);
           schrijven buiten het werkgeheugen ziet de test zelf aan de bewaakte woorden eromheen.
  64 bits  met de invaller tests/stub/build_r6e_card.h, zodat AddressSanitizer en UBSan mee kunnen draaien: die
           zeggen bij een fout ook waar. De renders komen uit de 32-bits test.
Nodig: clang++ (LLVM). Met --render komt er van elke soort een WAV in de map.
"""
import argparse
import glob
import os
import shutil
import subprocess
import sys

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
CHECKS = "signed-integer-overflow,bounds,shift-exponent,integer-divide-by-zero"


def clang():
    for candidate in (shutil.which("clang++"), r"C:\Program Files\LLVM\bin\clang++.exe"):
        if candidate and os.path.isfile(candidate):
            return candidate
    sys.exit("clang++ niet gevonden")


def build(exe, flags, include):
    sources = sorted(glob.glob(os.path.join(ROOT, "src", "*.cpp"))) + [os.path.join(ROOT, "tests", "host_test.cpp")]
    words = [clang(), "-std=c++17", "-O1", "-g", "-DOP1F_HOST", "-D_USE_MATH_DEFINES", "-D_CRT_SECURE_NO_WARNINGS",
             "-Wall", "-Wno-unused-function", "-Wno-unused-variable", "-Wno-unused-const-variable",
             "-I", include, "-I", os.path.join(ROOT, "src")] + flags + sources + ["-o", exe]
    done = subprocess.run(words, capture_output=True, text=True)
    if done.returncode:
        print(done.stderr)
    return done.returncode == 0


def main():
    ap = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    ap.add_argument("--open-field", default=os.path.join(os.path.dirname(ROOT), "open-field"))
    ap.add_argument("--render")
    ap.add_argument("--only", choices=("32", "64"))
    args = ap.parse_args()
    out = os.path.join(ROOT, "out", "host")
    os.makedirs(out, exist_ok=True)
    suffix = ".exe" if os.name == "nt" else ""
    worst = 0

    if args.only != "64":
        exe = os.path.join(out, "host_test_32" + suffix)
        if not build(exe, ["-m32", "-fsanitize=" + CHECKS, "-fsanitize-trap=" + CHECKS], os.path.join(args.open_field, "module")):
            sys.exit("de 32-bits test bouwt niet")
        words = [exe]
        if args.render:
            os.makedirs(args.render, exist_ok=True)
            words += ["--render", os.path.abspath(args.render)]
        print("== 32 bits, de echte header ==", flush=True)
        code = subprocess.run(words).returncode
        if code not in (0, 1):
            print("de test is GESTOPT (code %d): een overloop of een index buiten een tabel; de 64-bits test zegt waar" % code)
        worst = max(worst, 1 if code else 0)

    if args.only != "32":
        exe = os.path.join(out, "host_test_64" + suffix)
        print("\n== 64 bits, met AddressSanitizer en UBSan ==", flush=True)
        if not build(exe, ["-fsanitize=address,undefined", "-fno-sanitize=shift-base,alignment", "-fno-sanitize-recover=all"], os.path.join(ROOT, "tests", "stub")):
            print("de 64-bits test bouwt hier niet (geen sanitizers bij deze clang?): overgeslagen")
        else:
            env = dict(os.environ)
            if os.name == "nt":                                          # de DLL van AddressSanitizer staat bij clang
                lib = os.path.join(os.path.dirname(os.path.dirname(clang())), "lib", "clang")
                for found in glob.glob(os.path.join(lib, "*", "lib", "windows")):
                    env["PATH"] = found + os.pathsep + env.get("PATH", "")
            code = subprocess.run([exe], env=env).returncode
            worst = max(worst, 1 if code else 0)
    return worst


if __name__ == "__main__":
    sys.exit(main())
