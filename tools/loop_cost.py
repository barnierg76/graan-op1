#!/usr/bin/env python3
"""Een ruwe schatting van wat een blok kost, uit de assembly die de Blackfin-compiler schreef.

  python tools/loop_cost.py <map met *.cpp.s van de build>

Telt per functie de instructies in elke lus en schat het blok als de langste lus maal 64 frames (maal twee kanten
waar de functie per kant wordt aangeroepen is aan de lezer). open-field rekent ongeveer twee cycles per instructie
en telt daar de helft bij op. Dit is een schatting om `cycles` in recipe.json mee te kiezen; de echte meting staat
in de log van het apparaat (regel `effect: '<naam>' this period: ...`).
"""
import glob
import os
import re
import sys


def main():
    folder = sys.argv[1]
    for path in sorted(glob.glob(os.path.join(folder, "*.cpp.s"))):
        with open(path, encoding="utf-8", errors="replace") as f:
            lines = [l.rstrip() for l in f]
        func, labels, body = None, {}, []
        funcs = {}
        for l in lines:
            m = re.match(r"^([A-Za-z_][A-Za-z0-9_$]*):", l)
            if m:
                func = m.group(1)
                funcs[func] = {"labels": {}, "code": []}
                continue
            if func is None:
                continue
            m = re.match(r"^(\.L[0-9A-Za-z_$]+):", l)
            if m:
                funcs[func]["labels"][m.group(1)] = len(funcs[func]["code"])
                continue
            s = l.strip()
            if s and not s.startswith((".", "#", "//")):
                funcs[func]["code"].append(s)
        print(os.path.basename(path))
        for name, f in funcs.items():
            code, labels = f["code"], f["labels"]
            loops = []
            for i, s in enumerate(code):
                m = re.match(r"LSETUP\s*\(\s*(\.L\w+)\s*,\s*(\.L\w+)\s*\)", s)
                if m and m.group(1) in labels and m.group(2) in labels:
                    loops.append(labels[m.group(2)] - labels[m.group(1)] + 1)
            # lussen met een sprong terug in plaats van een hardware-lus
            for i, s in enumerate(code):
                m = re.search(r"(?:JUMP|IF\s+!?CC\s+JUMP)(?:\.[SL])?\s+(\.L\w+)", s, re.I)
                if m and m.group(1) in labels and labels[m.group(1)] <= i:
                    loops.append(i - labels[m.group(1)] + 1)
            if loops:
                longest = max(loops)
                print("  %-34s %4d instructies in totaal; langste lus %4d  -> ~%6d cycles per 64 frames (x2 + de helft)" % (name, len(code), longest, longest * 64 * 3))
    return 0


if __name__ == "__main__":
    sys.exit(main())
