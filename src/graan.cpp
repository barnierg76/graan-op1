// Graan for the OP-1 Field: BARNIR's granular micro-looper (the plug-in Graan) as one
// effect in the unit's lists of effects: one of the plug-in's eleven algorithms in one of its four variations, with a
// low-pass filter and a plate reverb ("space") behind it, each on or off.
//
// The four values the unit hands over are density, contour, linger and mix. The algorithm, its variation, the time
// (a division of the unit's tempo), the filter and the space are the pack's own: one word of settings a place
// (graan.h), which the page keeps with each sound.
//
// The engine follows src/dsp/EffectEngine.h of the plug-in: a capture buffer that keeps running, voices that play
// slices of it (vp_grain.h), and events on the boundary of every step of the time. Two things differ, to stay inside
// a block's time on the unit: there are eight voices where the plug-in has 96 (a cloud of mist is thinner), and an
// event starts on a block boundary of 64 frames (1.5 ms) and not on the frame. Modulation and HOLD are not here.

#include "vp.h"
#include "vp_grain.h"
#include "vp_plate.h"
#include "graan_tables.h"
#include "graan.h"

enum { WEAVE = 0, STEPS, STUTTER, MIST, STAIRS, PLUCK, SHUFFLE, GATE, CLIMB, TAPS, BEND };
enum { CAP = GRAAN_CAP, CAP_MASK = CAP - 1, RING = GRAAN_RING, RING_MASK = RING - 1, VOICES = GRAAN_VOICES, PENDING = 16, TAP_COUNT = 6,
       WINDOW_BITS = 24, GRID_LEAST = 1764, GRID_MOST = 88200 };

struct Pending { s32 delay, pitch, gain; u32 reverse; };

struct Graan {
    VpKnobs k;
    VpCap cap;
    VpRng rng;
    u32 grid, grid_phase, grid_count;
    s32 damp[2];
    VpDc dc[2];
    s32 fade;                   // 0 tot 32767: komt op na een nieuwe soort
    s32 through;                // hoeveel van het droge geluid erdoor gaat (stutter, shuffle, gate), Q15
    // per algoritme
    s32 slot[4];
    u32 round_robin, started;
    u32 step;
    s32 solo;                   // de stem die het geluid overneemt (stutter, shuffle) of de gaten vult (gate); -1 voor geen
    s32 sticky;
    u32 accum, clock;
    Pending pending[PENDING];
    // graan echo
    s32 tap_lp[2][TAP_COUNT];
    u32 wow_phase;
    s32 wow_value, wow_target;
    u32 alt_phase;
    s32 alt_sign;
    u32 shift_phase;
    VpCap ring;
    VpVoice voice[VOICES];
    s32 acc[2][VP_FRAMES];
    // what stands behind the engine
    u32 time;                   // the step of the time: 0 a thirty-second note, 1 a sixteenth, 2 an eighth, 3 a quarter, 4 a half
    s32 linger;                // the third knob, smoothed, in 256ths
    u32 post;                   // 1 the filter ran in the last block, 2 the space did
    u32 running;                // the algorithm and variation the engine runs now, as 4 x algorithm + variation + 1
    s32 gate;                   // how far the engine is faded in, 0 to 32767
    s32 filter_mix, space_mix;  // the same for the filter and the space
    s32 cut;                    // the filter's value, smoothed, Q15
    s32 warm;                   // how far the engine's input is let in after a start, 0 to 32767
    VpSvf svf[2];
    VpPlate plate;
    s32 dry[2][VP_FRAMES];
};
static_assert(sizeof(Graan) <= GRAAN_HEAD, "de kop van graan");

static inline s16* cap_of(Graan* s) { return (s16*)((char*)s + GRAAN_HEAD); }
static inline s16* ring_of(Graan* s) { return (s16*)((char*)s + GRAAN_HEAD) + 2 * CAP; }
static inline s32* plate_of(Graan* s) { return (s32*)((char*)s + GRAAN_HEAD) + CAP + RING; }

static void begin(Graan* s) {
    s->cap.head = s->cap.filled = 0;
    s->ring.head = s->ring.filled = 0;
    s->rng.s = 0x1234ABCDu;
    s->grid = 0;
    s->grid_phase = s->grid_count = 0;
    for (int c = 0; c < 2; ++c) {
        s->damp[c] = 0;
        s->dc[c].x1 = s->dc[c].y1 = 0;
        for (int t = 0; t < TAP_COUNT; ++t) s->tap_lp[c][t] = 0;
    }
    s->fade = 0;
    s->through = 32767;
    for (int i = 0; i < 4; ++i) s->slot[i] = -1;
    s->round_robin = s->started = s->step = 0;
    s->solo = s->sticky = -1;
    s->accum = s->clock = 0;
    for (int i = 0; i < PENDING; ++i) s->pending[i].delay = -1;
    s->wow_phase = 0;
    s->wow_value = s->wow_target = 0;
    s->alt_phase = 0;
    s->alt_sign = 1;
    s->shift_phase = 0;
    for (int i = 0; i < VOICES; ++i) s->voice[i].active = 0;
    s->time = 2;
}

// ---- hulpjes voor het begin van een stem

static inline u32 chance(Graan* s, s32 p) { return vp_rnd15(&s->rng) < p; }                       // p in Q15
static inline u32 pick(Graan* s, u32 n) { return ((vp_rnd(&s->rng) >> 16) * n) >> 16; }           // 0 tot n - 1
static inline u32 at_least(u32 v, u32 least) { return v < least ? least : v; }
static inline u32 part(u32 x, s32 q15) { return (u32)vp_mq15((s32)x, q15); }

// Een nieuwe stem: `len` frames die `back` frames terug beginnen, `semis` halve tonen hoger. 0 als er geen is.
static VpVoice* spawn(Graan* s, u32 back, u32 len, int semis, u32 att, u32 rel) {
    VpVoice* v = vp_voice_free(s->voice, VOICES);
    if (v == 0) return 0;
    if (back > (u32)CAP - 2048u) back = (u32)CAP - 2048u;
    if (len > back) len = back;
    if (!vp_voice_start(v, &s->cap, back, len, (u32)VP_RATIO[vp_clamp(semis, -12, 24) + 12], att, rel)) return 0;
    return v;
}
static inline void sides(VpVoice* v, u32 left, s32 near, s32 far) {
    v->pan_l = left ? near : far;
    v->pan_r = left ? far : near;
}

// ---- graan lus

// Weave: vier lagen van micro-lussen. Density is hoe vaak een laag verse inbreng pakt, contour hoe zacht de overgang.
static void weave_layer(Graan* s, int slot, s32 contour, s32 linger, u32 variation) {
    u32 grid = s->grid;
    VpVoice* v = 0;
    if (s->slot[slot] >= 0 && s->voice[s->slot[slot]].active && s->voice[s->slot[slot]].tag == slot + 1) v = &s->voice[s->slot[slot]];
    if (v == 0) {
        v = vp_voice_free(s->voice, VOICES);
        if (v == 0) return;
    }
    u32 edge = part(grid, vp_map(contour, 1966, 14746));                  // 0.06 tot 0.45 van de lus
    if (!vp_voice_start(v, &s->cap, grid, grid, 4096u, edge, edge)) return;
    s->slot[slot] = (s32)(v - s->voice);
    v->tag = slot + 1;
    v->loops = -1;
    v->gain = 27853;                                                    // 0.85
    v->gain_loop = vp_map(linger, 18022, 32767);                       // 0.55 tot 1
    sides(v, (slot & 1) == 0, 27853, 18022);
    if (slot == 3 && (variation == 1 || variation == 2)) v->rate = 8192u;      // B en C: een laag een octaaf hoger
    if (slot == 3 && variation == 3) v->rate = 2048u;                   // D: een laag op halve snelheid
    if (slot == 2 && variation >= 2) v->reverse = 1;                    // C en D: een laag achterstevoren
}
static void weave(Graan* s, s32 density, s32 contour, s32 linger, u32 variation) {
    if (!s->started) {
        for (int i = 0; i < 4; ++i) weave_layer(s, i, contour, linger, variation);
        s->started = 1;
        return;
    }
    if (chance(s, density)) {
        u32 n = 1u + (density > 26214 ? pick(s, 2) : 0u);
        for (u32 i = 0; i < n; ++i) weave_layer(s, (int)(s->round_robin++ & 3u), contour, linger, variation);
    }
    for (int i = 0; i < 4; ++i)                                         // een laag die uitgestorven is, komt terug
        if ((s->slot[i] < 0 || !s->voice[s->slot[i]].active) && chance(s, 13107 + vp_mq15(19661, density))) weave_layer(s, i, contour, linger, variation);
}

// Steps: een sequencer van acht stappen; elke stap pakt een stukje en speelt het met de toonhoogte, lengte en
// richting uit zijn tabel. Density is hoeveel stappen klinken.
struct SeqStep { signed char pitch, len_shift, reverse, rank; };        // len_shift: de lengte is de tijd gedeeld door 2^len_shift
static const SeqStep SEQ[4][8] = {
    { { 0, 0, 0, 0 }, { 0, 0, 0, 4 }, { 0, 1, 0, 2 }, { 0, 0, 0, 6 }, { 0, 1, 0, 1 }, { 12, 1, 0, 5 }, { 0, 0, 0, 3 }, { 7, 2, 0, 7 } },          // A: opbouwend
    { { 0, 0, 0, 0 }, { 12, 1, 0, 2 }, { -12, 0, 1, 4 }, { 12, 1, 0, 1 }, { 0, 0, 0, 3 }, { 12, 1, 0, 6 }, { 24, 1, 0, 5 }, { 12, 2, 0, 7 } },     // B: octaafladder
    { { 0, 0, 0, 0 }, { 0, 0, 1, 1 }, { 7, 0, 0, 2 }, { 0, 1, 1, 3 }, { -5, 0, 0, 4 }, { 0, 0, 1, 5 }, { 12, 1, 0, 6 }, { 7, 1, 1, 7 } },          // C: omgekeerde zwellen
    { { 0, 2, 1, 0 }, { 12, 1, 0, 3 }, { 7, 2, 0, 1 }, { -12, 1, 1, 5 }, { 5, 2, 0, 2 }, { 12, 2, 0, 7 }, { 0, 1, 1, 4 }, { 7, 2, 0, 6 } },        // D: verstrooid
};
static void steps(Graan* s, s32 density, s32 contour, s32 linger, u32 variation) {
    const SeqStep* st = &SEQ[variation][s->step & 7u];
    ++s->step;
    if ((st->rank << 12) > density + 1966) return;                     // deze stap zwijgt bij deze dichtheid
    u32 len = at_least(s->grid >> st->len_shift, 256u);
    u32 edge = part(len, vp_map(contour, 328, 11469));                    // 0.01 tot 0.35 van het stukje
    VpVoice* v = spawn(s, len, len, st->pitch, at_least(edge >> 1, 96u), at_least(edge, 96u));
    if (v == 0) return;
    v->reverse = (u32)st->reverse;
    s32 loops = (s32)(((v->rate << st->len_shift) + 4095u) >> 12);      // genoeg keren om de stap te vullen
    v->loops = linger > 13107 ? 2 * loops : loops;
    v->gain_loop = vp_map(linger, 14746, 30147);                       // 0.45 tot 0.92
    v->gain = 29491;                                                    // 0.9
    sides(v, s->step & 1u, 26870, 19661);
}

// Stutter: het geluid gaat droog door tot een hapering een stukje pakt en het als een mitrailleur herhaalt.
static void stutter(Graan* s, s32 density, s32 contour, s32 linger, u32 variation) {
    if (s->solo >= 0 && s->voice[s->solo].active) return;
    s->solo = -1;
    if (!chance(s, vp_mq15(density, 30147))) return;                   // kans 0.92 x density
    s32 bias = 3 * contour + vp_mq15(39322, vp_rnd_bipolar(&s->rng));     // contour x 3 plus of min 1.2, Q15
    u32 len = at_least(s->grid >> vp_clamp(bias >> 15, 0, 3), 480u);
    VpVoice* v = spawn(s, len, len, 0, 160u, 220u);
    if (v == 0) return;
    v->loops = 2 + (s32)pick(s, 3u + (u32)((density * 12) >> 15));
    v->gain_loop = vp_map(linger, 19661, 32767);                       // 0.6 tot 1
    if (variation == 1) v->reverse = chance(s, 16384);                  // B: omkeringen
    if (variation == 2 && chance(s, 14746)) v->rate = 2048u;            // C: de band zakt in
    if (variation == 3) {                                               // D: alles door elkaar
        s32 r = vp_rnd15(&s->rng);
        if (r < 9830) v->rate = 8192u; else if (r < 16384) v->rate = 2048u;
        v->reverse = chance(s, 9830);
    }
    s->solo = (s32)(v - s->voice);
}

// ---- graan korrel

// Mist: een wolk van korrels, toevallig gestrooid. De variaties leggen er octaven en omkeringen in.
static void mist(Graan* s, s32 density, s32 contour, u32 variation, u32 frames) {
    s->accum += (u32)vp_map(density, 95, 3994) * (frames >> 6);        // 1 tot 42 korrels per seconde, in 65536sten per blok
    while (s->accum >= 65536u) {
        s->accum -= 65536u;
        u32 len = (u32)vp_map(contour, 2646, 48510);                      // 0.06 tot 1.1 s
        u32 window = vp_max((s32)(2u * s->grid), (s32)(len + (len >> 1)));
        static const signed char SETS[4][4] = { { 0, 0, 0, 0 }, { 0, 0, 12, 0 }, { 0, 12, -12, 0 }, { 0, 12, 7, 12 } };
        VpVoice* v = spawn(s, len + part(window, vp_rnd15(&s->rng)), len, SETS[variation][vp_rnd(&s->rng) >> 30], len >> 1, len >> 1);
        if (v == 0) return;
        v->rate = (u32)((s32)v->rate + (((s32)v->rate * (vp_rnd_bipolar(&s->rng) >> 8)) >> 15));   // een paar cent ontstemd
        v->gain = vp_map(density, 24576, 9830);                        // een dichtere wolk heeft zachtere korrels
        if (variation == 2) v->reverse = chance(s, 16384);
        if (variation == 3) v->reverse = chance(s, 8192);
        vp_voice_pan(v, 4915 + vp_mq15(22938, vp_rnd15(&s->rng)));
    }
}

// Stairs: korrels op een snelle klok die door een reeks intervallen klimmen of dalen.
static void stairs(Graan* s, s32 density, s32 contour, u32 variation, u32 frames) {
    static const u16 ONE_OVER[9] = { 0, 65535, 32768, 21845, 16384, 13107, 10923, 9362, 8192 };
    u32 clock = at_least((u32)vp_mu16((s32)s->grid, ONE_OVER[1 + ((density * 7 + 16384) >> 15)]), 64u);   // de tijd gedeeld door 1 tot 8
    s->clock += frames;
    if (s->clock < clock) return;
    s->clock = 0;
    static const signed char RISE[4][4] = { { 0, 5, 7, 12 }, { 0, -5, -7, -12 }, { 0, 12, 0, -12 }, { 0, 7, 12, 19 } };
    int semis = RISE[variation][s->step & 3u];
    ++s->step;
    u32 len = (u32)vp_clamp((s32)part(clock, vp_map(contour, 19661, 32767)) + (s32)part(clock, vp_map(contour, 0, 32767)) + (s32)part(clock, vp_map(contour, 0, 19661)), 1323, 88200);   // klok x (0.6 tot 2.6)
    VpVoice* v = spawn(s, len, len, semis, part(len, 13107), len >> 1);
    if (v == 0) return;
    v->gain = 20316;                                                    // 0.62
    sides(v, s->step & 1u, 29491, 13763);                               // heen en weer
}

// Pluck: op elke achtste een vlaag snelle aanslagen, als een hand over snaren.
static void pluck(Graan* s, s32 density, s32 contour, u32 variation) {
    static const u16 ONE_OVER[12] = { 0, 32767, 16384, 10923, 8192, 6554, 5461, 4681, 4096, 3641, 3277, 2979 };
    u32 hits = 2u + (u32)((density * 10) >> 15);
    if (hits > 12u) hits = 12u;
    u32 spread = part(s->grid, vp_map(contour, 4915, 27853));             // 0.15 tot 0.85 van de tijd
    u32 at = 0;
    for (u32 i = 0; i < hits; ++i) {
        while (at < (u32)PENDING && s->pending[at].delay >= 0) ++at;
        if (at >= (u32)PENDING) return;
        Pending* p = &s->pending[at];
        p->delay = (s32)part(spread, GR_PLUCK_AT[(hits - 2u) * 12u + i]);
        p->gain = 14746 + vp_mq15(18022, vp_min((s32)(i * ONE_OVER[hits - 1u]), 32767));        // een crescendo van 0.45 naar 1
        p->pitch = 0;
        p->reverse = 0;
        if (variation == 1) p->pitch = (i & 1u) ? 12 : 0;               // B: octaafglans
        if (variation == 2) p->reverse = 1;                             // C: achterstevoren
        if (variation == 3) { static const signed char CHORD[3] = { 0, 7, 12 }; p->pitch = CHORD[i - 3u * ((i * 21846u) >> 16)]; }   // D: gebroken
    }
}
static void pluck_due(Graan* s, u32 frames) {
    for (int i = 0; i < PENDING; ++i) {
        Pending* p = &s->pending[i];
        if (p->delay < 0) continue;
        p->delay -= (s32)frames;
        if (p->delay >= 0) continue;
        u32 len = at_least(part(s->grid, 18022), 720u);                 // 0.55 van de tijd
        VpVoice* v = spawn(s, len, len, p->pitch, 88u, part(len, 22938));
        if (v == 0) continue;
        v->reverse = p->reverse;
        v->gain = vp_mq15(p->gain, 27853);
        vp_voice_pan(v, 8192 + (vp_rnd15(&s->rng) >> 1));
    }
}

// ---- cuts

// Shuffle: de tijd door elkaar. Elk blok is het geluid van nu of een blok van eerder in de maat.
static void shuffle(Graan* s, s32 density, s32 contour, s32 linger, u32 variation) {
    static const signed char BACK[4][8] = { { 2, 1, 4, 1, 2, 3, 1, 5 }, { 1, 2, 1, 3, 1, 2, 5, 7 }, { 3, 1, 2, 6, 1, 4, 2, 1 }, { 1, 5, 2, 7, 3, 1, 6, 2 } };
    s->solo = -1;
    u32 moved = chance(s, density);
    s32 back = BACK[variation][s->grid_count & 7u];
    if (s->sticky >= 0 && chance(s, vp_mq15(linger, 22938))) { moved = 1; back = s->sticky; }   // blokken blijven plakken
    if (!moved) { s->sticky = -1; return; }
    s->sticky = back;
    u32 grid = s->grid;
    u32 edge = part(grid, vp_map(contour, 131, 7209));                    // 0.004 tot 0.22 van het blok
    VpVoice* v = spawn(s, grid * (u32)back, grid, 0, at_least(part(edge, 19661), 64u), at_least(edge, 64u));
    if (v == 0) return;
    if (variation == 2 && chance(s, 13107)) v->reverse = 1;
    if (variation == 3) {
        s32 r = vp_rnd15(&s->rng);
        if (r < 8192) { v->rate = 8192u; v->loops = 2; } else if (r < 13107) v->rate = 2048u;
        v->reverse = chance(s, 8192);
    }
    s->solo = (s32)(v - s->voice);
}

// Gate: een ritmische poort over zestien stappen. In B en D vult een bevroren lusje de gaten.
static const signed char OPEN[4][16] = {
    { 15, 3, 11, 1, 13, 5, 9, 0, 14, 4, 10, 2, 12, 6, 8, 7 },
    { 15, 13, 2, 11, 9, 0, 14, 4, 12, 1, 10, 6, 8, 3, 7, 5 },
    { 14, 1, 9, 5, 13, 3, 15, 0, 12, 7, 10, 2, 11, 4, 8, 6 },
    { 15, 7, 13, 3, 14, 5, 12, 1, 11, 6, 10, 0, 9, 4, 8, 2 },
};
static u32 gating(Graan* s, s32 density, s32 linger, u32 variation) {
    u32 closed = (OPEN[variation][s->grid_count & 15u] << 11) < density;
    u32 frozen = s->solo >= 0 && s->voice[s->solo].active;
    if ((variation & 1u) && closed) {
        if (!frozen) {
            u32 grid = s->grid, edge = part(grid, 6554);
            VpVoice* v = spawn(s, grid, grid, 0, edge, edge);
            if (v) {
                v->loops = -1;
                v->gain = 26214;                                        // 0.8
                v->gain_loop = vp_map(linger, 16384, 31785);           // 0.5 tot 0.97
                s->solo = (s32)(v - s->voice);
            }
        }
    } else if (!closed && s->solo >= 0) {
        s->voice[s->solo].loops = 1;                                    // het lusje maakt zijn ronde af
        s->solo = -1;
    }
    return closed;
}

// Climb: elk stukje komt terug op de toonhoogten van een intervalpatroon: arpeggio's uit wat je erin speelt.
static void climb(Graan* s, s32 density, s32 contour, s32 linger, u32 variation) {
    static const signed char NOTES[4][8] = { { 0, 5, 7, 12, 0, 5, 7, 12 }, { 12, 7, 5, 0, 12, 7, 5, 0 }, { 0, 7, 12, 7, 0, 5, 12, 5 }, { 0, 12, 24, 12, 0, 12, 24, 12 } };
    static const signed char RANK[8] = { 0, 4, 2, 6, 1, 5, 3, 7 };
    u32 at = s->step & (variation == 2 ? 7u : 3u);
    ++s->step;
    if ((RANK[at] << 12) > density + vp_mq15(density, 4915)) return;  // weinig density laat stappen weg
    int semis = NOTES[variation][at];
    if (density > 27853 && (s->step & 3u) == 2u) semis += 12;
    u32 grid = s->grid;
    VpVoice* v = spawn(s, grid, grid, semis, at_least(part(grid, 328), 64u), at_least(part(grid, vp_map(contour, 2621, 29491)), 128u));
    if (v == 0) return;
    v->loops = (s32)at_least((v->rate + 2048u) >> 12, 1u);
    if (linger > 16384) v->loops += (linger * 3) >> 15;
    v->gain_loop = vp_map(linger, 16384, 27853);                       // 0.5 tot 0.85
    v->gain = 29491;
    sides(v, s->step & 1u, 26214, 20316);
}

// ---- wat de families delen: de tijd, de grens, de stemmen, de opname en de mix

static void grid_now(Graan* s, u32 period) {
    u32 beat = vp_beat(period);
    u32 step = s->time >= 4u ? beat << 1 : beat >> (3u - s->time);
    s->grid = (u32)vp_clamp((s32)step, GRID_LEAST, GRID_MOST);
}

static void voices(Graan* s, const Op1fEffectBlock* now, u32 frames, u32 algo, u32 variation, s32 density, s32 contour, s32 linger, s32 mix) {
    if (s->grid == 0) grid_now(s, now->period);
    u32 closed = 0;
    s->grid_phase += frames;
    if (s->grid_phase >= s->grid) {
        s->grid_phase -= s->grid;
        if (s->grid_phase >= s->grid) s->grid_phase = 0;
        grid_now(s, now->period);                                       // een nieuwe tijd geldt vanaf een grens
        ++s->grid_count;
        switch (algo) {
            case WEAVE:    weave(s, density, contour, linger, variation); break;
            case STEPS:  steps(s, density, contour, linger, variation); break;
            case STUTTER: stutter(s, density, contour, linger, variation); break;
            case PLUCK:     pluck(s, density, contour, variation); break;
            case SHUFFLE:    shuffle(s, density, contour, linger, variation); break;
            case CLIMB:       climb(s, density, contour, linger, variation); break;
            default: break;
        }
    }
    if (algo == MIST) mist(s, density, contour, variation, frames);
    if (algo == STAIRS) stairs(s, density, contour, variation, frames);
    if (algo == PLUCK) pluck_due(s, frames);
    if (algo == GATE) closed = gating(s, density, linger, variation);

    s16* cap = cap_of(s);
    s32* acc_l = s->acc[0];
    s32* acc_r = s->acc[1];
    for (u32 i = 0; i < frames; ++i) acc_l[i] = acc_r[i] = 0;
    for (int v = 0; v < VOICES; ++v) vp_voice_render(&s->voice[v], cap, CAP_MASK, acc_l, acc_r, frames);

    // Hoeveel van het droge geluid door het natte heen komt: bij stutter en shuffle alles zolang geen stem het
    // overneemt, bij gate wat de poort doorlaat. Over het blok schuift het naar zijn nieuwe waarde.
    s32 through_to = 0, level = 32767, regen = 0;
    if (algo == STUTTER || algo == SHUFFLE) through_to = (s->solo >= 0 && s->voice[s->solo].active) ? 0 : 32767;
    if (algo == GATE) {
        // de poort schuift in 1.2 tot 50 ms open en dicht
        s32 step = (s32)vp_udiv(32768u * frames, (u32)vp_map(contour, 53, 2205));
        through_to = s->through + vp_clamp((closed ? 0 : 32767) - s->through, -step, step);
    }
    if (algo == WEAVE) level = 22938;                                  // 0.7
    if (algo == STEPS) level = 27853;                                // 0.85
    if (algo == CLIMB) level = 29491;                                     // 0.9
    if (algo == MIST) regen = vp_mq15(linger, 18022);                  // de wolk neemt zichzelf weer op
    if (algo == STAIRS) regen = linger >> 1;
    if (algo == PLUCK) regen = vp_mq15(linger, 13107);
    s32 through = s->through, through_step = (through_to - through) >> 6;
    s32 fade = s->fade, fade_step = (32767 - fade) >> 6;
    s32 damp_l = s->damp[0], damp_r = s->damp[1];
    VpDc dc_l = s->dc[0], dc_r = s->dc[1];
    for (u32 i = 0; i < frames; ++i) {
        s32 l = vp_in(now->left[i]), r = vp_in(now->right[i]);
        through += through_step;
        fade += fade_step;
        s32 vl = vp_sat27(acc_l[i]), vr = vp_sat27(acc_r[i]);
        s32 wl, wr;
        if (algo == GATE) {                                        // het bevroren lusje komt op waar de poort sluit
            s32 open = vp_clamp(through, 0, 32767);
            wl = vp_mq15(l, open) + vp_mq15(vl, 32767 - open);
            wr = vp_mq15(r, open) + vp_mq15(vr, 32767 - open);
        } else {
            wl = vp_mq15(vl, level) + vp_mq15(l, through);
            wr = vp_mq15(vr, level) + vp_mq15(r, through);
        }
        wl = vp_dc(&dc_l, vp_mq15(wl, fade));
        wr = vp_dc(&dc_r, vp_mq15(wr, fade));
        s32 cl = l, cr = r;
        if (regen) {
            cl += vp_tanh(vp_mq15(vp_lp(&damp_l, wl, GR_FB_DAMP_A), regen));
            cr += vp_tanh(vp_mq15(vp_lp(&damp_r, wr, GR_FB_DAMP_A), regen));
        }
        vp_cap_write(cap, CAP_MASK, &s->cap, cl, cr);
        now->left[i] = vp_mixed(l, wl, mix);
        now->right[i] = vp_mixed(r, wr, mix);
    }
    vp_cap_done(&s->cap, frames, CAP);
    s->through = through_to;
    s->fade = 32767;
    s->damp[0] = damp_l; s->damp[1] = damp_r;
    s->dc[0] = dc_l; s->dc[1] = dc_r;
}

// ---- graan echo

static inline void ring_frame(const s16* buf, u32 mask, u32 head, u32 filled, u32 back_q12, s32* l, s32* r) {
    u32 di = back_q12 >> 12;
    if (di + 2u > filled) { *l = *r = 0; return; }
    const s16* a = buf + (((head - 1u - di) & mask) << 1);
    const s16* b = buf + (((head - 2u - di) & mask) << 1);
    s32 f = (s32)(back_q12 & 0xfffu);
    *l = (a[0] + (((b[0] - a[0]) * f) >> 12)) << 12;
    *r = (a[1] + (((b[1] - a[1]) * f) >> 12)) << 12;
}

// Hetzelfde, met de vierpunts-Hermite van de plug-in: voor een leesplek die schuift (de wow van bend, de taps van de
// toonhoogteverschuiver), waar lineair interpoleren het hoog dof maakt.
static inline void ring_frame_h(const s16* buf, u32 mask, u32 head, u32 filled, u32 back_q12, s32* l, s32* r) {
    u32 di = back_q12 >> 12;
    if (di + 3u > filled) { *l = *r = 0; return; }
    u32 at = head - 1u - di;
    const s16* x0 = buf + ((at & mask) << 1);
    const s16* x1 = buf + (((at - 1u) & mask) << 1);
    const s16* x2 = buf + (((at - 2u) & mask) << 1);
    const s16* xm = di ? buf + (((at + 1u) & mask) << 1) : x0;
    s32 t = (s32)(back_q12 & 0xfffu);
    for (int c = 0; c < 2; ++c) {
        s32 cc = (x1[c] - xm[c]) >> 1;
        s32 w = x0[c] - x1[c];
        s32 a = w + cc + ((x2[c] - x0[c]) >> 1);
        s32 b = w + a;
        s32 y = (((((((a * t) >> 12) - b) * t) >> 12) + cc) * t >> 12) + x0[c];
        *(c ? r : l) = vp_clamp(y, -32768, 32767) << 12;
    }
}

// Taps: een ritmische echo met meer taps. De variaties leggen de taps anders; contour is de helderheid, linger de terugkoppeling.
static void tapped(Graan* s, const Op1fEffectBlock* now, u32 frames, s32 density, s32 contour_q8, s32 linger, u32 variation, s32 mix) {
    static const u16 TAP[4][TAP_COUNT] = { { 256, 512, 768, 1024, 1536, 2048 }, { 192, 384, 576, 768, 1152, 1536 },      // recht; gepunteerd
                                      { 256, 414, 670, 1084, 1499, 1755 }, { 128, 256, 448, 640, 896, 1280 } };     // gulden snede; tuimelend
    u32 count = 1u + (u32)((density * 5 + 16384) >> 15);
    u32 back[TAP_COUNT];
    s32 coef[TAP_COUNT], gain_near[TAP_COUNT], gain_far[TAP_COUNT];
    s32 cut = vp_tab(GR_TAP_IDX, (u32)contour_q8);
    for (u32 t = 0; t < count; ++t) {
        u32 d = (s->grid * TAP[variation][t]) >> 8;
        back[t] = (u32)vp_clamp((s32)d, 128, CAP - 256) << 12;
        coef[t] = vp_lpc(cut - (s32)t * GR_TAP_STEP);                   // elke tap een stap doffer
        gain_near[t] = vp_min(GR_TAP_GAIN[t], 32767);
        gain_far[t] = vp_mq15(gain_near[t], 18022);                     // de andere kant op 0.55
    }
    s32 fb = vp_mq15(linger, 26870);                                   // 0.82 x linger
    s16* buf = cap_of(s);
    s32 damp_l = s->damp[0], damp_r = s->damp[1];
    VpDc dc_l = s->dc[0], dc_r = s->dc[1];
    s32 fade = s->fade, fade_step = (32767 - fade) >> 6;
    for (u32 i = 0; i < frames; ++i) {
        s32 l = vp_in(now->left[i]), r = vp_in(now->right[i]);
        s32 sum_l = 0, sum_r = 0, tl = 0, tr = 0;
        for (u32 t = 0; t < count; ++t) {
            ring_frame(buf, CAP_MASK, s->cap.head + 1u, s->cap.filled, back[t], &tl, &tr);
            tl = vp_lp(&s->tap_lp[0][t], tl, coef[t]);
            tr = vp_lp(&s->tap_lp[1][t], tr, coef[t]);
            sum_l += vp_mq15(tl, (t & 1u) ? gain_far[t] : gain_near[t]);
            sum_r += vp_mq15(tr, (t & 1u) ? gain_near[t] : gain_far[t]);
        }
        vp_cap_write(buf, CAP_MASK, &s->cap, vp_tanh(l + vp_mq15(vp_lp(&damp_l, tl, GR_FB_DAMP_A), fb)), vp_tanh(r + vp_mq15(vp_lp(&damp_r, tr, GR_FB_DAMP_A), fb)));
        fade += fade_step;
        s32 wl = vp_dc(&dc_l, vp_mq15(sum_l - (sum_l >> 2), fade));     // x 0.75
        s32 wr = vp_dc(&dc_r, vp_mq15(sum_r - (sum_r >> 2), fade));
        now->left[i] = vp_mixed(l, wl, mix);
        now->right[i] = vp_mixed(r, wr, mix);
    }
    vp_cap_done(&s->cap, frames, CAP);
    s->fade = 32767;
    s->damp[0] = damp_l; s->damp[1] = damp_r;
    s->dc[0] = dc_l; s->dc[1] = dc_r;
}

// De snelheid voor een toonhoogte in 256sten van een halve toon, tussen de tabelwaarden door.
static u32 ratio_of(s32 semis_q8) {
    semis_q8 = vp_clamp(semis_q8, -12 << 8, 12 << 8) + (12 << 8);
    s32 a = VP_RATIO[semis_q8 >> 8], b = VP_RATIO[(semis_q8 >> 8) + 1];
    return (u32)(a + (((b - a) * (semis_q8 & 255)) >> 8));
}

// Bend: een echo met een toonhoogteverschuiver in de terugkoppeling: elke herhaling klimt of daalt.
static void bend(Graan* s, const Op1fEffectBlock* now, u32 frames, s32 density, s32 contour, s32 linger, u32 variation, s32 mix) {
    u32 len = (u32)vp_clamp((s32)(2u * s->grid), 2205, CAP - 8192);
    u32 before = s->wow_phase;
    s->wow_phase += GR_WOW_INC * (frames >> 6);
    if (s->wow_phase < before) s->wow_target = vp_rnd_bipolar(&s->rng);
    s->wow_value += vp_mq15(s->wow_target - s->wow_value, 119);
    u32 back = (len << 12) + (u32)vp_mq15(vp_mq15((s32)(len << 12), 1638), vp_mq15(s->wow_value, density));   // x (1 + 0.05 wow x density)

    s32 semis;                                                          // in 256sten van een halve toon
    if (variation == 0) { semis = vp_mq15(24 << 8, contour - 16384); if (vp_abs(semis) < 307) semis = 0; }      // A: plus of min 12
    else if (variation == 1) semis = vp_mq15(12 << 8, contour);           // B: omhoog
    else if (variation == 2) semis = -vp_mq15(12 << 8, contour);          // C: omlaag
    else {                                                              // D: om en om
        semis = s->alt_sign * vp_mq15(12 << 8, contour);
        s->alt_phase += frames;
        if (s->alt_phase >= len) { s->alt_phase = 0; s->alt_sign = -s->alt_sign; }
    }
    s32 step = 4096 - (s32)ratio_of(semis);                             // 1 - verhouding, Q12
    u32 shifting = vp_abs(semis) > 12;
    s32 fb = vp_min(vp_mq15(linger, 30147), 30474);                    // 0.92 x linger, hoogstens 0.93

    s16* buf = cap_of(s);
    s16* ring = ring_of(s);
    const u32 wrap = (1u << WINDOW_BITS) - 1u;
    u32 phase = s->shift_phase;
    s32 damp_l = s->damp[0], damp_r = s->damp[1];
    VpDc dc_l = s->dc[0], dc_r = s->dc[1];
    s32 fade = s->fade, fade_step = (32767 - fade) >> 6;
    for (u32 i = 0; i < frames; ++i) {
        s32 l = vp_in(now->left[i]), r = vp_in(now->right[i]);
        s32 dl, dr;
        ring_frame_h(buf, CAP_MASK, s->cap.head + 1u, s->cap.filled, back, &dl, &dr);
        s32 sl = dl, sr = dr;
        if (shifting) {                                                 // twee kruisende taps over een venster van 4096 frames
            vp_cap_write(ring, RING_MASK, &s->ring, dl, dr);
            phase = (phase + (u32)step) & wrap;
            u32 other = (phase + (1u << (WINDOW_BITS - 1))) & wrap;
            s32 l1, r1, l2, r2;
            ring_frame_h(ring, RING_MASK, s->ring.head, s->ring.filled, phase, &l1, &r1);
            ring_frame_h(ring, RING_MASK, s->ring.head, s->ring.filled, other, &l2, &r2);
            s32 g1 = vp_min(vp_sin(phase << 7) >> 12, 32767), g2 = vp_min(vp_sin(other << 7) >> 12, 32767);
            sl = vp_mq15(l1, g1) + vp_mq15(l2, g2);
            sr = vp_mq15(r1, g1) + vp_mq15(r2, g2);
        }
        vp_cap_write(buf, CAP_MASK, &s->cap, vp_tanh(l + vp_mq15(vp_lp(&damp_l, sl, GR_BEND_DAMP_A), fb)), vp_tanh(r + vp_mq15(vp_lp(&damp_r, sr, GR_BEND_DAMP_A), fb)));
        fade += fade_step;
        s32 wl = vp_dc(&dc_l, vp_mq15(vp_mq15(dl, 29491), fade));       // x 0.9
        s32 wr = vp_dc(&dc_r, vp_mq15(vp_mq15(dr, 29491), fade));
        now->left[i] = vp_mixed(l, wl, mix);
        now->right[i] = vp_mixed(r, wr, mix);
    }
    vp_cap_done(&s->cap, frames, CAP);
    if (shifting) vp_cap_done(&s->ring, frames, RING);
    s->shift_phase = phase;
    s->fade = 32767;
    s->damp[0] = damp_l; s->damp[1] = damp_r;
    s->dc[0] = dc_l; s->dc[1] = dc_r;
}

// ---- the effect: the engine, then the filter, then the space, then the mix
//
// Nothing switches at once: another algorithm or variation fades the engine out, changes it, and fades it in again;
// the filter and the space fade in and out. A switch in the middle of a sound would be a click.

enum { FULL = 32767, STEP = FULL / 6 + 1, SPACE_STEP = FULL / 24 + 1 };     // six blocks are 9 ms, twenty-four 35 ms

static inline s32 toward(s32 from, s32 target, s32 step) { return from + vp_clamp(target - from, -step, step); }

extern "C" void graan_process(const Op1fEffectBlock* now) OP1F_NAMED("graan_process");
extern "C" void graan_process(const Op1fEffectBlock* now) {
    if (now->bytes < (u32)VP_BLOCK_LEVEL_8 || now->state == 0) return;
    Graan* s = (Graan*)now->state;
    u32 set = graan_set[graan_place(now->place)];
    if (set == 0) set = (u32)GRAAN_SET_START;
    u32 wanted = vp_min((s32)(set & 15u), BEND) * 4u + ((set >> 4) & 3u) + 1u;
    if (now->fresh) { s->running = wanted; s->gate = 0; s->filter_mix = 0; s->space_mix = 0; s->post = 0; }
    if (s->gate == 0) s->running = wanted;                // silent: free to become another algorithm
    u32 algo = (s->running - 1u) >> 2, variation = (s->running - 1u) & 3u;
    int knobs[4] = { (int)s->running, now->values[0], now->values[1], now->values[3] };
    s32 linger_to = vp_clamp(now->values[2], 0, 100) << 8;
    if (vp_knobs(&s->k, knobs, now->fresh, 44u)) {         // fresh, or another algorithm or variation: the engine starts anew
        begin(s);
        s->linger = linger_to;
        s->warm = 0;
    }
    s->linger += (linger_to - s->linger + (linger_to > s->linger ? 7 : 0)) >> 3;
    u32 time = vp_min((s32)((set >> 6) & 7u), 4);
    if (time != s->time) { s->time = time; if (algo >= (u32)TAPS) grid_now(s, now->period); }
    u32 frames = now->frames > (u32)VP_FRAMES ? (u32)VP_FRAMES : now->frames;
    s32 density = vp_q15(s->k.a), contour = vp_q15(s->k.b), linger = vp_q15(s->linger), mix = vp_q15(s->k.mix);
    int* left = now->left;
    int* right = now->right;
    for (u32 i = 0; i < frames; ++i) { s->dry[0][i] = left[i]; s->dry[1][i] = right[i]; }
    if (s->warm != FULL) {                                 // an engine that starts takes its input in gently: a capture that begins
        s32 warm_to = toward(s->warm, FULL, STEP);         // in the middle of a wave would click when an echo reads its start
        s32 step = (warm_to - s->warm) >> 6;
        for (int c = 0; c < 2; ++c) {
            int* side = c ? right : left;
            s32 warm = s->warm;
            for (u32 i = 0; i < frames; ++i) { warm += step; side[i] = vp_mq15(side[i], vp_clamp(warm, 0, FULL)); }
        }
        s->warm = warm_to;
    }

    // the engine, all wet
    if (algo < (u32)TAPS) {
        voices(s, now, frames, algo, variation, density, contour, linger, FULL);
    } else {
        if (s->grid == 0 || (s->cap.head & 0x3ffu) < frames) grid_now(s, now->period);     // the time follows the tempo, a few times a second
        if (algo == (u32)TAPS) tapped(s, now, frames, density, s->k.b, linger, variation, FULL);
        else bend(s, now, frames, density, contour, linger, variation, FULL);
    }
    s32 gate_to = toward(s->gate, s->running == wanted ? FULL : 0, STEP);
    if (s->gate != FULL || gate_to != FULL) {              // the engine fading in or out
        s32 step = (gate_to - s->gate) >> 6;
        for (int c = 0; c < 2; ++c) {
            int* side = c ? right : left;
            s32 gate = s->gate;
            for (u32 i = 0; i < frames; ++i) { gate += step; side[i] = vp_mq15(side[i], vp_clamp(gate, 0, FULL)); }
        }
    }
    s->gate = gate_to;

    // the filter: a low-pass over what the engine gave
    u32 post = 0;
    s32 filter_to = toward(s->filter_mix, (set & (u32)GRAAN_FILTER_ON) ? FULL : 0, STEP);
    if (s->filter_mix != 0 || filter_to != 0) {
        post |= 1u;
        VpSvfCoef coef;
        s32 cut = vp_min(vp_clamp((s32)((set >> 9) & 127u), 0, 100) * 328, FULL);          // 0 to 100 as Q15
        if (!(s->post & 1u)) { s->svf[0].ic1 = s->svf[0].ic2 = s->svf[1].ic1 = s->svf[1].ic2 = 0; s->cut = cut; }
        s->cut += (cut - s->cut + (cut > s->cut ? 7 : 0)) >> 3;
        vp_svf_set(&coef, vp_tang(vp_map(s->cut, GR_FILTER_LO, GR_FILTER_HI)), 9102);      // Q 0.9
        s32 step = (filter_to - s->filter_mix) >> 6;
        for (int c = 0; c < 2; ++c) {
            int* side = c ? right : left;
            VpSvf f = s->svf[c];
            s32 in = s->filter_mix;
            for (u32 i = 0; i < frames; ++i) {
                s32 lp, bp, hp;
                s32 x = vp_in(side[i]);
                vp_svf(&f, &coef, x, &lp, &bp, &hp);
                in += step;
                side[i] = vp_mixed(x, lp, vp_clamp(in, 0, FULL));
            }
            s->svf[c] = f;
        }
    }
    s->filter_mix = filter_to;

    // the space: the plate reverb, added to what the engine gave
    s32 space_to = toward(s->space_mix, (set & (u32)GRAAN_SPACE_ON) ? FULL : 0, SPACE_STEP);
    if (s->space_mix != 0 || space_to != 0) {
        post |= 2u;
        if (!(s->post & 2u)) vp_plate_begin(&s->plate);
        s32 amount = vp_min(vp_clamp((s32)((set >> 16) & 127u), 0, 100) * 328, FULL);
        if (vp_plate_clear(&s->plate, plate_of(s)))
            vp_plate_run(&s->plate, plate_of(s), left, right, frames, 27853, VP_PL_DAMP[50], FULL, vp_mq15(vp_mq15(amount, 29491), space_to));
    }
    s->space_mix = space_to;
    s->post = post;

    // the mix
    if (mix == 0) {
        for (u32 i = 0; i < frames; ++i) { left[i] = s->dry[0][i]; right[i] = s->dry[1][i]; }
        return;
    }
    for (u32 i = 0; i < frames; ++i) {
        left[i] = vp_mixed(vp_in(s->dry[0][i]), vp_in(left[i]), mix);
        right[i] = vp_mixed(vp_in(s->dry[1][i]), vp_in(right[i]), mix);
    }
}
