// graan.h: what the sources of the pack `graan` share.
//
// Graan is one effect: an algorithm of the plug-in's eleven in one of four variations, a low-pass filter and a
// plate reverb ("space") behind it. The unit's four knobs are density, contour, linger and mix, and those are the
// effect's four values: the unit keeps them, and its LFOs move them. The rest is the pack's own: kept with each
// sound and with the master through level 7, and held here in one word a place, which the page writes and the
// sound work reads.

#ifndef GRAAN_H
#define GRAAN_H

#include "vp.h"
#include "vp_tables.h"

// The working memory of a place: a head with what the effect remembers, the capture buffer (5.9 s of stereo in 16
// bits), the ring of bend's pitch shifter, and the lines of the space.
enum {
    GRAAN_HEAD = 4096,
    GRAAN_CAP = 1 << 18,
    GRAAN_RING = 1 << 13,
    GRAAN_VOICES = 8,
    GRAAN_BYTES = GRAAN_HEAD + 4 * GRAAN_CAP + 4 * GRAAN_RING + 4 * VP_PL_WORDS,
};

enum { GRAAN_ALGORITHMS = 11, GRAAN_TIMES = 5 };

// A place's settings, in one word:
//   bits 0 to 3    the algorithm, 0 to 10: weave, steps, stutter, mist, stairs, pluck, shuffle, gate, climb,
//                  taps, bend
//   bits 4, 5      the variation, 0 to 3 (A to D)
//   bits 6 to 8    the time, 0 to 4: a 32nd, a 16th, an 8th, a quarter, a half note
//   bits 9 to 15   the filter, 0 to 100
//   bits 16 to 22  the space, 0 to 100
//   bit 23, 24     the filter on, the space on
//   bit 25         always set: a word of 0 means nothing was set yet, and the starting values hold
// Places 0 to 7 are the synth's sounds, 8 to 15 the drum's, 16 the master; 17 stands for a place inside another pack.
enum { GRAAN_PLACES = 18, GRAAN_FILTER_ON = 1 << 23, GRAAN_SPACE_ON = 1 << 24, GRAAN_SET = 1 << 25,
       GRAAN_SET_START = 3 | (2 << 6) | (60 << 9) | (40 << 16) | GRAAN_SET };            // mist a, an eighth, filter and space ready but off
extern volatile u32 graan_set[GRAAN_PLACES];
static inline u32 graan_place(u32 place) { return place < 17u ? place : 17u; }

// The pack's card, written by tools/pack_build.py from recipe.json.
extern "C" const Op1fCard op1f_card_graan OP1F_NAMED("op1f_card_graan");

#endif
