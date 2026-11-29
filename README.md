# Graan for the OP-1 Field

A granular micro-looper for the OP-1 Field: it keeps listening to what you play and plays pieces of the last few seconds back as loops, clouds of grains, cut-up blocks or echoes, in time with the tempo. It shows up in the unit's own lists of effects, with a page of its own.

It is a pack for [open-field](https://github.com/LaP0573/open-field): one file, [`graan.pack`](graan.pack), that you copy onto the unit like a sample.

**Unofficial, and at your own risk.** open-field changes the firmware of your unit; read its [NOTICE](https://github.com/LaP0573/open-field/blob/main/NOTICE.md) and its [guide](https://github.com/LaP0573/open-field/blob/main/docs/guide.md) first. A pack runs inside the firmware and can read and write the files on the unit. This pack is not made or endorsed by Teenage Engineering.

## What Graan is

Graan ("grain" in Dutch) is a granular micro-looper by BARNIR, written as a plug-in for a DAW. It records what comes in, all the time, into a short memory, and an algorithm plays slices of that memory back over the sound: a slice repeated, a handful of them an octave up, a beat put in another order. You play a few notes and get a texture, a rhythm or a tail made of your own playing.

There are eleven algorithms in four groups, and each has four variations (a to d) that change its character: other intervals, slices reversed, a layer at half speed.

| Group | Algorithm | What it does |
| --- | --- | --- |
| loops | `weave` | layers of small loops that fade into each other: an ambient bed |
| | `steps` | a sequencer of eight steps that plays slices at its own pitches |
| | `stutter` | the sound passes dry until a hiccup grabs a slice and repeats it fast |
| grains | `mist` | a cloud of grains scattered at random |
| | `stairs` | grains on a fast clock that climb or fall through a row of intervals |
| | `pluck` | on every beat a burst of quick strikes, like a hand across strings |
| cuts | `shuffle` | the bar in another order: each block is now, or a block from earlier |
| | `gate` | a rhythmic gate; in b and d a frozen loop fills the gaps |
| | `climb` | arpeggios made of what you played |
| echoes | `taps` | a rhythmic echo with up to six taps |
| | `bend` | an echo whose every repeat is pitched up or down |

Behind the algorithm stand a low-pass **filter** and a plate reverb, the **space**, each on or off.

This pack is that engine written again for the OP-1 Field. You do not need the plug-in or a computer to use it: once the file is on the unit, the effect is there.

## What you need

- **An OP-1 Field** (not the original OP-1) on **OS 1.7.3**.
- **open-field on that unit**, base 49 or later: the start screen says `1.7.3 - open-field 0.31` or a higher number. open-field's [install page](https://lap0573.github.io/open-field/) puts it on, and its [guide](https://github.com/LaP0573/open-field/blob/main/docs/guide.md) says what that asks of you and what can go wrong. Read it first: installing open-field is the risky part, and it is your decision.
- **A computer and a USB cable**, to copy one file. Windows, a Mac or Linux.
- **[`graan.pack`](graan.pack)** from this repository (press the download button on its page). It is 30 KB.

Nothing else. You do not have to build anything; the rest of this repository is the source the file was built from.

## Install

**From open-field's install page** (any computer; on a Mac this is the only way):

1. Switch the unit on as usual, plug it in, open [the install page](https://lap0573.github.io/open-field/) in Chrome or Edge and press **connect**.
2. In the packs section, press the **+** at the end of the list and pick `graan.pack`.
3. Send the change. The unit asks on its own screen: T1 confirms.

**Or by hand**, on a computer that shows the unit as a drive:

1. Put the unit in its disk mode (shift + COM, then T4).
2. Copy `graan.pack` into the folder `packs`, beside `base.pack`.
3. Leave the disk mode and switch the unit off and on.

**To remove it:** delete `graan.pack` from `packs` and restart. **If the unit does not start:** hold the help key while you switch it on. No pack is read then, and you can delete the file in the disk mode.

## Use

On a synth or a drum sound, press shift + T3 and pick `graan` in the list of effects. For the master, pick it in the mixer's list of effects. T3 then shows its page, with a column for each knob:

| Knob | Turn | Click | Shift + turn |
| --- | --- | --- | --- |
| blue | **density**: how much happens | the next algorithm (with shift: the one before) | the time: 1/32, 1/16, 1/8, 1/4 or 1/2 note |
| ochre | **contour**: the shape of a slice, its length or its edges | the next variation, a to d | |
| grey | **linger**: how long things stay and repeat | the filter on or off | the filter's cutoff |
| red | **mix**: dry to wet | the space on or off | how much space |

Density, contour, linger and mix are the effect's own four values: the unit's LFOs can move them and the unit saves them. The rest is kept with each sound and with the master, in the unit's own files.

A new sound starts on `mist` a, at an eighth note, with the filter and the space off.

**Give it something to work with.** The effect plays from what it has just captured, so play a few beats before you expect something back. Everything runs in time with the unit's tempo.

**It keeps the tempo, not the place of the beat.** open-field tells an effect how long a beat is, not where it falls. The grid of `steps`, `gate`, `shuffle` and the others starts when the effect starts and then runs at the unit's tempo, so its steps need not fall on the beats of the tape.

## Status

**Version 5.** What has and has not run on a unit:

- Versions 2 to 5 ran on one unit, the author's: the page, its clicks and turns and the kept settings worked.
- Version 2 was too heavy with the space on; version 3 is lighter and switches softly; version 4 shows the names of the algorithms and knobs as the plug-in has them.
- Version 5 does the same work in less time ([Cost](#cost)): on that unit it took 63,000 to 75,000 cycles a block on average where version 3 took 82,000.

## How it differs from the plug-in

- **Eight voices, not 96.** For ten of the eleven algorithms that makes no difference. A cloud of `mist` is thinner, and 2 to 4 dB softer.
- **An event starts on a block boundary** of 64 frames: within 1.5 ms, not on the sample.
- **The capture is 16 bits** and 5.9 seconds long (the plug-in: float, 24 seconds). At a very slow tempo `shuffle` reaches less far back.
- **One filter, a low-pass**, where the plug-in has a low cut beside it.
- **No modulation, no freeze, no looper.**
- **No tails.** Switch the effect off and it is silent at once.

## How close it is

The same test music was sent through this pack's engine and through the plug-in's own, with the two time grids aligned, and level and tone compared. For 40 of the 44 algorithm-and-variation pairs the level is within 1.5 dB, for most within 0.3 dB. The four of `mist` are 2 to 4 dB softer (see above). It is not, and cannot be, the same sample for sample: chance falls differently and it works in fixed point.

The tool that does the comparison needs the plug-in's source, which is not public, so it is not in this repository.

## Cost

The base lets an effect declare at most 84,000 processor cycles a block of 64 frames, and switches it off at a place when it goes far over (the page then says `switched off`; pick the effect again to give it another go). Measured on a unit, with version 1:

| | Cycles a block, on average |
| --- | --- |
| shuffle, gate, climb | about 22,000 |
| taps, bend | 47,000 to 57,000 |

With version 2 on a unit, an algorithm alone took 36,000 to 71,000 cycles (the 71,000 is probably `mist`), and with the filter and the space on 107,000 to 146,000: over what the pack declares. In version 3 the space runs at half the sample rate; it took about 82,000 on average over a long session and 99,000 at most, with single blocks up to 117,000.

Version 5 has the multiply written out for the Blackfin's own 16-bit multiplier (`src/vp.h`; the compiler makes two 32-bit multiplies of it), checked on the unit itself against the old form, and a space whose lines lie in one ring and whose block is done in two short passes. On a unit it took 63,000 to 75,000 cycles on average, with single blocks up to 90,000 and once 100,000; it was not switched off. Which algorithm and whether the filter and the space were on was not logged. So it runs inside what the pack declares, and a single block of its heaviest settings goes a little over. The line to look for in the unit's log is `effect: 'graan' this period:`. With room to spare, `GRAAN_VOICES` in `src/graan.h` can go up and `mist` gets fuller.

Nothing switches at once: another algorithm or variation fades the engine out, changes it, and fades it in; the filter and the space fade in and out. `python tests/clicks.py` measures the sharpest bend in the output around each change against what the algorithm makes by itself: picking another algorithm, the filter and the mix all come out at about 1. Switching the space reads 2 to 10. That is probably the reverb's own texture arriving (it is drawn out from half the sample rate) rather than a jump, but it has not been checked by ear.

The working memory is 1.2 MB for each place the effect plays at (a sound, and the master).

## Build it yourself

Only if you want to change it. You need Python 3 and a checkout of open-field with `open-xy` and the Blackfin toolchain in it (open-field's [docs/build.md](https://github.com/LaP0573/open-field/blob/main/docs/build.md) says how). This pack was built with open-field at commit `7470afb` (release 0.31).

```bash
python build.py --open-field ../open-field
```

That copies `src/` to `<open-field>/barnir/graan/`, has open-field's tools write the card (`graan_card.s`) from `src/recipe.json`, builds the pack into `out/graan.pack` and prints what it holds. With open-field beside this repository, `--open-field` can be left out.

## Test on a computer

```bash
python tests/run.py                      # 32 bits with the real header, and 64 bits with AddressSanitizer and UBSan
python tests/run.py --render luisteren   # and a WAV of every algorithm and variation to listen to
python tests/clicks.py                   # a hunt for clicks at every switch
```

The test calls the same sources the way the base does, block by block. It checks every algorithm and variation (silence in gives silence out, a mix of 0 leaves the sound alone, a loud signal with the knobs in every corner and at three tempos wraps nothing, music in gives something back, no factor leaves the range the unit's multiply takes), the filter and the space with every setting moving, and the page: clicks and turns, settings kept, read back, and replaced when another sound is loaded. Nothing may write outside its working memory and no arithmetic may overflow. It needs clang++ (LLVM).

## What is where

| | |
| --- | --- |
| `graan.pack` | The built pack, ready to copy |
| `src/graan.cpp` | The effect: the eleven algorithms, the filter, the space, the mix |
| `src/graan_page.cpp` | The page, its keys and knobs, and the settings it keeps |
| `src/vp.h`, `vp_grain.h`, `vp_plate.h`, `vp_page.h` | Shared building blocks: fixed-point arithmetic, tables for tanh and sine, the capture buffer and its voices, the plate reverb, the page's drawing |
| `src/recipe.json` | What the pack asks of the base; written by `tools/make_recipe.py` |
| `src/*_tables.h` | Tables, written by `tools/gen_tables.py` |
| `tests/` | The PC tests and a stand-in for the base's header |

The sound code keeps open-field's rules: no floating point, no division or remainder, no 64-bit multiply, no library, nothing large on the stack. `src/vp.h` says how. Some comments in the engine, the tests and the tools are still in Dutch.

Kleur, BARNIR's multi-effect, is a pack too: [kleur-op1](https://github.com/barnierg76/kleur-op1).
