#!/usr/bin/env python3
"""Writes src/recipe.json: what the pack is and what it asks of the base.

  python tools/make_recipe.py

The recipe is plain JSON and may be changed by hand too. `state_bytes` is GRAAN_BYTES of src/graan.h, and 21888 is
VP_PL_WORDS of src/vp_tables.h: change them together.
"""
import json
import os

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
STATE = 4096 + 4 * (1 << 18) + 4 * (1 << 13) + 4 * 21888
FILES = ["synth", "drum", "master"]


def value(name, start):
    return {"name": name, "low": 0, "high": 100, "start": start}


RECIPE = {
    "about": "Graan for the OP-1 Field: BARNIR's granular micro-looper as one effect in the unit's own lists of effects (open-field, levels 7, 8 and 10). One of eleven algorithms in one of four variations, with a low-pass filter and a plate reverb behind it, in time with the unit's tempo. The four knobs are density, contour, linger and mix; the knobs' clicks pick the algorithm and its variation and switch the filter and the space, and shift and a turn sets the time, the filter and the space. It changes no place of the firmware and needs the base. build.py builds it.",
    "name": "graan", "version": 4, "interface": 1, "build": "barnir_graan",
    "sources": ["barnir/graan/graan.cpp", "barnir/graan/graan_page.cpp", "barnir/graan/graan_card.s"],
    "works_with": [], "serves": [], "exports": [], "pictures": [],
    "card": {"level": 10, "frame": "graan_frame", "pick": None, "pictures": False, "input": "graan_input", "asks": [
        {"kind": "effect", "name": "graan", "rides": "delay", "mono": False, "tails": False, "cycles": 84000,
         "state_bytes": STATE, "state_align": 32, "process": "graan_process", "reset": None, "shown": "graan_shown",
         "params": [value("density", 50), value("contour", 50), value("linger", 50), value("mix", 60)]},
        {"kind": "keeps", "name": "graan", "changed": "graan_changed", "keys": [{"name": "graan_set", "files": FILES}]},
    ]},
    "marks": [], "named": True, "sum": True, "path": None,
}

with open(os.path.join(ROOT, "src", "recipe.json"), "w", encoding="utf-8", newline="\n") as f:
    f.write(json.dumps(RECIPE, indent=2, ensure_ascii=False) + "\n")
print("src/recipe.json written; state_bytes %d" % STATE)
