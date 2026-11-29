#!/usr/bin/env python3
"""Bouwt het pack van deze repo met de tools en headers van open-field.

  python build.py [--open-field <checkout van open-field>] [--out out]

Wat het doet:
  1. kopieert src/ naar <open-field>/barnir/<pack>/ (de tools van open-field lezen bronnen onder hun eigen map);
  2. laat tools/pack_build.py de kaart (<pack>_card.s) uit recipe.json schrijven en zet die terug in src/;
  3. bouwt het pack (pack_build.py build3) en zet <pack>.pack in de map --out;
  4. laat zien wat er in het bestand zit (pack_build.py check).

Nodig: een checkout van open-field met daarin open-xy en de Blackfin-toolchain (open-field/docs/build.md). Staat
die naast deze repo (../open-field), dan hoeft --open-field niet. Alleen de standaardbibliotheek.
"""
import argparse
import json
import os
import shutil
import subprocess
import sys

ROOT = os.path.dirname(os.path.abspath(__file__))
SRC = os.path.join(ROOT, "src")
PROFILE = "profiles/op1f-1.7.3.json"


def run(words, cwd):
    print("$ " + " ".join(words))
    done = subprocess.run([sys.executable, "-I", "-B"] + words, cwd=cwd)
    if done.returncode:
        sys.exit("%s antwoordde %d" % (words[0], done.returncode))


def main():
    ap = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    ap.add_argument("--open-field", default=os.path.join(os.path.dirname(ROOT), "open-field"))
    ap.add_argument("--out", default=os.path.join(ROOT, "out"))
    args = ap.parse_args()
    of = os.path.abspath(args.open_field)
    if not os.path.isfile(os.path.join(of, "tools", "pack_build.py")):
        sys.exit("%s is geen checkout van open-field" % of)
    with open(os.path.join(SRC, "recipe.json"), encoding="utf-8") as f:
        name = json.load(f)["name"]
    staged = os.path.join(of, "barnir", name)
    if os.path.isdir(staged):
        shutil.rmtree(staged)
    shutil.copytree(SRC, staged)
    card = "barnir/%s/%s_card.s" % (name, name)
    recipe = "barnir/%s/recipe.json" % name
    run(["tools/pack_build.py", "card", "--recipe", recipe, "--out", card], of)
    shutil.copyfile(os.path.join(of, card), os.path.join(SRC, name + "_card.s"))
    build_dir = os.path.join(of, "build-barnir-" + name)
    if os.path.isdir(build_dir):
        shutil.rmtree(build_dir)
    os.makedirs(args.out, exist_ok=True)
    pack = os.path.join(os.path.abspath(args.out), name + ".pack")
    if os.path.exists(pack):
        os.remove(pack)
    run(["tools/pack_build.py", "build3", "--recipe", recipe, "--profile", PROFILE, "--out", pack, "--build-dir", build_dir], of)
    run(["tools/pack_build.py", "check", "--pack", pack], of)
    print("\n%s: %d bytes" % (pack, os.path.getsize(pack)))


if __name__ == "__main__":
    main()
