#!/usr/bin/env python3
"""Schrijft de tabellen waar de fixed-point code uit leest: alles wat op de pc een sinus, tanh, macht of deling
zou zijn. Op de OP-1 Field mag de audiocode geen floating point, geen deling en geen bibliotheek gebruiken, dus
staat de uitkomst hier vooraf uitgerekend.

  python tools/gen_tables.py            schrijft src/vp_tables.h en de tabellen van het pack in deze repo
  python tools/gen_tables.py --check    schrijft niets; antwoordt 1 als een bestand anders zou worden

Alleen de standaardbibliotheek. De tabellen staan in de repo; draai dit alleen opnieuw na een wijziging hier.
"""
import math
import os
import sys

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
SRC = os.path.join(ROOT, "src")
SR = 44100.0
ONE = 1 << 27          # het werkformaat: Q27, 1.0 = 2^27
Q15 = 32768
GRID = 128             # het frequentieraster: f(i) = 20 Hz x 1000^(i / 128)


def freq_of(i):
    return 20.0 * 1000.0 ** (i / GRID)


def idx_of(hz):
    """De plek van een frequentie op het raster, in 256sten."""
    return int(round(256.0 * GRID * math.log(hz / 20.0) / math.log(1000.0)))


def lpc(hz):
    """De coefficient van een eenpolig laagdoorlaatfilter, Q15."""
    hz = min(max(hz, 5.0), SR * 0.45)
    return int(round((1.0 - math.exp(-2.0 * math.pi * hz / SR)) * Q15))


def tang(hz):
    """tan(pi f / sr) voor het state-variable filter, Q20."""
    hz = min(max(hz, 20.0), SR * 0.45)
    return int(round(math.tan(math.pi * hz / SR) * (1 << 20)))


def table(name, values, kind="int", per_line=8):
    out = ["static const %s %s[%d] = {" % (kind, name, len(values))]
    for i in range(0, len(values), per_line):
        out.append("    " + ", ".join(str(int(v)) for v in values[i:i + per_line]) + ",")
    out.append("};")
    return "\n".join(out)


def enum(pairs):
    return "enum {\n" + "\n".join("    %s = %d," % (k, int(v)) for k, v in pairs) + "\n};"


def knob(f):
    """Een tabel over een knop van 0 tot 100, met een extra waarde erachter voor de interpolatie."""
    return [f(min(i, 100) / 100.0) for i in range(102)]


HEAD = "// Gemaakt door tools/gen_tables.py; niet met de hand wijzigen.\n"


def shared():
    parts = [HEAD, "#ifndef VP_TABLES_H", "#define VP_TABLES_H", ""]
    parts.append("// tanh((i - 256) / 64) in Q27, i from 0 to 513: the range -4 to 4, read with linear interpolation. Both signs")
    parts.append("// are in the table, so that a lookup needs no sign taken off and put back.")
    parts.append(table("VP_TANH", [round(math.tanh((i - 256) / 64.0) * ONE) for i in range(514)]))
    parts.append("// sin(2 pi i / 256) in Q27, i van 0 tot 256.")
    parts.append(table("VP_SIN", [round(math.sin(2.0 * math.pi * i / 256.0) * ONE) for i in range(257)]))
    parts.append("// Eenpolig laagdoorlaat: 1 - exp(-2 pi f / sr) in Q15 op het frequentieraster f(i) = 20 Hz x 1000^(i / 128).")
    parts.append(table("VP_LPC", [lpc(freq_of(i)) for i in range(GRID + 2)]))
    parts.append("// State-variable filter: tan(pi f / sr) in Q20 op hetzelfde raster.")
    parts.append(table("VP_TANG", [tang(freq_of(i)) for i in range(GRID + 2)]))
    # The plate reverb (vp_plate.h): line lengths at 44.1 kHz. All lines lie in one ring behind one write index: line k
    # writes at (w + AT_k) and reads `back` frames ago at (w + AT_k - back), and the ATs lie far enough apart that no
    # line writes over what the line beside it still has to read.
    plate_sr = SR / 2.0                                    # the tank runs at half the sample rate
    scale = plate_sr / 29761.0

    def S(n):
        return max(4, int(round(n * scale)))

    def plate_lpc(hz):
        hz = min(max(hz, 5.0), plate_sr * 0.45)
        return int(round((1.0 - math.exp(-2.0 * math.pi * hz / plate_sr)) * Q15))

    def pow2(n):
        size = 64
        while size < n + 16:
            size <<= 1
        return size
    lens = [("PRE", S(300)), ("IN0", S(142)), ("IN1", S(107)), ("IN2", S(379)), ("IN3", S(277)),
            ("AP1L", S(672)), ("AP2L", S(1800)), ("AP1R", S(908)), ("AP2R", S(2656)),
            ("D1L", S(4453)), ("D2L", S(3720)), ("D1R", S(4217)), ("D2R", S(3163))]
    L = dict(lens)
    c, at = [], 0
    for name, n in lens:
        room = 64 if name.startswith("AP1") else n            # the modulated allpass only ever reads just behind its write place
        at += room + 2
        c += [("VP_PL_%s" % name, n), ("VP_PL_%s_AT" % name, at)]
    ring = 16384
    assert at + 2 < ring, "the plate's lines do not fit its ring"
    c += [("VP_PL_RING", ring), ("VP_PL_MASK", ring - 1), ("VP_PL_WORDS", 21888)]      # the room a place keeps for it, as before
    # An output tap: `norm` of the way along the line, as a delay behind the frame just written.
    taps = [("D1R_A", "D1R", 0.21, 2), ("D1R_B", "D1R", 0.66, 2), ("AP2R_A", "AP2R", 0.41, 1), ("D2R_A", "D2R", 0.27, 2),
            ("D1L_A", "D1L", 0.55, 2), ("AP2L_A", "AP2L", 0.16, 1), ("D2L_A", "D2L", 0.06, 2),
            ("D1L_B", "D1L", 0.19, 2), ("D1L_C", "D1L", 0.72, 2), ("AP2L_B", "AP2L", 0.36, 1), ("D2L_B", "D2L", 0.31, 2),
            ("D1R_C", "D1R", 0.59, 2), ("AP2R_B", "AP2R", 0.13, 1), ("D2R_B", "D2R", 0.08, 2)]
    for name, line, norm, less in taps:
        c.append(("VP_PL_T_%s" % name, L[line] - 1 - int(norm * (L[line] - less))))
    c += [("VP_PL_BAND_A", plate_lpc(9500.0)), ("VP_PL_MOD_INC", round(0.9 * 64.0 * 2.0 ** 32 / SR)),
          ("VP_PL_MOD_DEPTH", round(11.0 * 16.0 * plate_sr / SR))]     # 11 frames at the full rate, in sixteenths of a tank frame
    parts.append("// The plate reverb: line lengths, where each line writes in the ring (behind the shared write index), and the output taps.")
    parts.append(enum(c))
    parts.append("// The plate's damping: a one-pole from 7500 Hz (0) to 3800 Hz (100), Q15.")
    parts.append(table("VP_PL_DAMP", knob(lambda a: plate_lpc(7500.0 - 3700.0 * a))))
    parts.append("// 2^(n / 12) in Q12 voor n van -12 tot 24 halve tonen: de afspeelsnelheid van een toonhoogte.")
    parts.append(table("VP_RATIO", [round(2.0 ** (n / 12.0) * 4096) for n in range(-12, 25)]))
    # The page (vp_page.h): a ring of twenty dots over 300 degrees, as a knob's travel, and a soft dot.
    ring = []
    for i in range(20):
        t = math.radians(-150.0 + i * 300.0 / 19.0)
        ring += [round(30.0 * math.sin(t)), round(-30.0 * math.cos(t))]
    parts.append("// The page: the places of a ring's twenty dots around its centre (x, y), from bottom left round the top to bottom right.")
    parts.append(table("VP_RING", ring, "signed char", 10))
    glow = []
    for y in range(7):
        for x in range(7):
            d = math.hypot(x - 3.0, y - 3.0)
            glow.append(255 if d < 1.2 else max(0, round(255 * math.exp(-(d - 1.2) * 1.05) * 0.75)))
    parts.append("// The page: a lit dot with its glow, seven by seven, as cover from 0 to 255.")
    parts.append(table("VP_GLOW", glow, "unsigned char", 7))
    parts += ["", "#endif", ""]
    return "\n\n".join(parts[:4]) + "\n" + "\n\n".join(parts[4:-3]) + "\n\n#endif\n"


def kleur():
    p = [HEAD, "#ifndef KLEUR_TABLES_H", "#define KLEUR_TABLES_H", ""]
    c = []
    # --- colour
    c += [("KA_TONE_LO", idx_of(800.0)), ("KA_TONE_HI", idx_of(12800.0)), ("KA_HP_A", lpc(120.0))]
    p.append("// Drive: de niveaucorrectie 1 / (sqrt(1 + 18 A) x 0.9), Q14.")
    p.append(table("KA_DRIVE_COMP", knob(lambda a: round(16384.0 / (math.sqrt(1.0 + 18.0 * a) * 0.9)))))
    p.append("// Fuzz: tanh(bias x g) met bias 0.12 A en g 4 + 90 A, Q27; en de niveaucorrectie 0.5 / (0.4 + 0.5 A), Q14.")
    p.append(table("KA_FUZZ_TB", knob(lambda a: round(math.tanh(0.12 * a * (4.0 + 90.0 * a)) * ONE))))
    p.append(table("KA_FUZZ_COMP", knob(lambda a: round(16384.0 * 0.5 / (0.4 + 0.5 * a)))))
    p.append("// Sing: tan(pi f / sr) voor f van 120 tot 2600 Hz (lineair in B), Q20; en k = 1 / (6 + 6 A), Q13.")
    p.append(table("KA_SING_G", knob(lambda b: tang(120.0 + 2480.0 * b))))
    p.append(table("KA_SING_K", knob(lambda a: round(8192.0 / (6.0 + 6.0 * a)))))
    p.append("// Bloom: de stap per blok van 64 frames in Q30 voor een stijgtijd van 0.05 tot 1.6 s.")
    p.append(table("KA_BLOOM_INC", knob(lambda a: round((1 << 30) * 64.0 / ((0.05 + 1.55 * a) * SR)))))
    # --- motion
    per_block = 64.0 * 2.0 ** 32 / SR             # fase per blok voor 1 Hz
    c += [("BE_VIB_LO", round(0.3 * per_block)), ("BE_VIB_HI", round(9.0 * per_block)),
          ("BE_TR_LO", round(0.5 * per_block)), ("BE_TR_HI", round(14.0 * per_block)),
          ("BE_DBL_LO", round(0.012 * SR * 4096)), ("BE_DBL_HI", round(0.12 * SR * 4096)),
          ("BE_VIB_CENTRE", round(0.008 * SR * 4096)), ("BE_VIB_DEPTH", round(0.0045 * SR * 4096)),
          ("BE_WARBLE_INTERVAL", round(SR / 4.0))]
    p.append("// Phaser: de fase per blok voor 0.05 x 90^A Hz.")
    p.append(table("BE_PH_INC", knob(lambda a: round(0.05 * 90.0 ** a * per_block)), "unsigned"))
    p.append("// Phaser: de allpass-coefficient (tan - 1) / (tan + 1) voor f = 280 x 6^(0.5 + 0.5 lfo), lfo = -1 + j / 32, Q15.")

    def ph_a(j):
        f = 280.0 * 6.0 ** (0.5 + 0.5 * (-1.0 + min(j, 64) / 32.0))
        t = math.tan(math.pi * f / SR)
        return round((t - 1.0) / (t + 1.0) * Q15)
    p.append(table("BE_PH_A", [ph_a(j) for j in range(66)]))
    p.append("// Tremolo: 1 / tanh(1 + 14 morph) in Q14, morph = i / 100.")
    p.append(table("BE_TR_NORM", knob(lambda m: round(16384.0 / math.tanh(1.0 + 14.0 * m)))))
    p.append("// Pitch: 1 - verhouding in Q12 voor de negen intervallen -12, -7, -5, -3, 0, 3, 5, 7, 12.")
    p.append(table("BE_SHIFT_STEP", [round((1.0 - 2.0 ** (s / 12.0)) * 4096) for s in (-12, -7, -5, -3, 0, 3, 5, 7, 12)]))
    # --- ruimte
    c += [("RU_BBD_A", lpc(3000.0)), ("RU_TAPE_LP_A", lpc(5200.0)), ("RU_TAPE_HP_A", lpc(140.0)),
          ("RU_CAS_LFO_INC", round(0.6 * per_block)), ("RU_WOW_INTERVAL", round(SR / 0.9))]
    # --- wear
    c += [("SL_FILT_LO", idx_of(60.0)), ("SL_FILT_HI", idx_of(18000.0)),
          ("SL_CAS_LO", idx_of(12000.0)), ("SL_CAS_HI", idx_of(12000.0 * 0.18)),
          ("SL_CAS_CENTRE", round(0.012 * SR * 4096)), ("SL_CAS_DEPTH", round(0.005 * SR * 4096)),
          ("SL_WOW_INTERVAL", round(SR / 0.8)), ("SL_FLUTTER_INTERVAL", round(SR / 6.5)),
          ("SL_DROP_COEF", round((1.0 - math.exp(-64.0 / (0.006 * SR))) * Q15)),
          ("SL_DROP_RISE", round(2.5 * 64.0 / SR * Q15))]
    p.append("// Press: r^0.85 in Q15 voor r = j / 64.")
    p.append(table("SL_POW085", [round((min(j, 64) / 64.0) ** 0.85 * Q15) for j in range(66)]))
    p.append("// Static: het aantal stappen 6 + 42 (1 - B), en 2^27 / stappen.")
    steps = knob(lambda b: round(6.0 + 42.0 * (1.0 - b)))
    p.append(table("SL_STEPS", steps))
    p.append(table("SL_STEPS_INV", [ONE // s for s in steps]))
    p.insert(4, enum(c))
    return "\n\n".join(p[:4]) + "\n" + "\n\n".join(p[4:]) + "\n\n#endif\n"


def graan():
    p = [HEAD, "#ifndef GRAAN_TABLES_H", "#define GRAAN_TABLES_H", ""]
    c = [("GR_FB_DAMP_A", lpc(4200.0)), ("GR_BEND_DAMP_A", lpc(5200.0)),
         ("GR_TAP_STEP", round(-256.0 * GRID * math.log(0.82) / math.log(1000.0))),
         ("GR_WOW_INC", round(0.31 * 64.0 * 2.0 ** 32 / SR)),
         ("GR_FILTER_LO", idx_of(120.0)), ("GR_FILTER_HI", idx_of(18000.0))]
    p.append(enum(c))
    p.append("// Taps: de plek op het frequentieraster (in 256sten) van 1400 tot 11000 Hz, lineair in de knop contour.")
    p.append(table("GR_TAP_IDX", knob(lambda v: idx_of(1400.0 + 9600.0 * v))))
    p.append("// Taps: het niveau van tap t, 0.84^t, Q15.")
    p.append(table("GR_TAP_GAIN", [round(0.84 ** t * Q15) for t in range(6)]))
    p.append("// Pluck: de plek van slag i van n in de spreiding, (i / (n - 1))^1.6 in Q15, voor n van 2 tot 12: rij n - 2.")
    rows = []
    for n in range(2, 13):
        rows += [round((i / (n - 1.0)) ** 1.6 * 32767) if i < n else 0 for i in range(12)]
    p.append(table("GR_PLUCK_AT", rows, per_line=12))
    return "\n\n".join(p[:4]) + "\n" + "\n\n".join(p[4:]) + "\n\n#endif\n"


def main():
    check = "--check" in sys.argv[1:]
    files = {"vp_tables.h": shared()}
    if os.path.isfile(os.path.join(SRC, "kleur_chain.cpp")) or os.path.basename(ROOT).startswith("kleur"):
        files["kleur_tables.h"] = kleur()
    if os.path.isfile(os.path.join(SRC, "graan.cpp")) or os.path.basename(ROOT).startswith("graan"):
        files["graan_tables.h"] = graan()
    differs = 0
    for name, text in sorted(files.items()):
        path = os.path.join(SRC, name)
        old = None
        if os.path.isfile(path):
            with open(path, encoding="utf-8", newline="") as f:
                old = f.read()
        if old == text:
            print("gelijk    %s" % name)
            continue
        differs += 1
        if check:
            print("ANDERS    %s" % name)
        else:
            with open(path, "w", encoding="utf-8", newline="") as f:
                f.write(text)
            print("geschreven %s" % name)
    return 1 if check and differs else 0


if __name__ == "__main__":
    sys.exit(main())
