// vp_grain.h: een opnamebuffer die doorloopt en stemmen die er stukjes uit afspelen: de kern van elk korrel- en
// micro-loop-effect (CaptureBuffer.h van de plug-ins, omgezet naar fixed-point).
//
// De buffer is stereo in 16 bits, een macht van twee frames lang, links en rechts naast elkaar. Zestien bits houdt
// een stem goedkoop: een frame maal een versterking is dan een enkele vermenigvuldiging. Een stem leest een stuk
// vanaf een vaste plek in de buffer, vooruit of achteruit, op elke snelheid, een of meer keren, onder een trapezium
// met afgeronde flanken. De versterking van een stem wordt per blok uitgerekend en binnen het blok recht
// doorgetrokken; alleen in het blok waarin een stem aan het eind van zijn stuk komt, wordt hij frame voor frame
// uitgerekend.

#ifndef VP_GRAIN_H
#define VP_GRAIN_H

#include "vp.h"

struct VpCap { u32 head, filled; };

static inline void vp_cap_write(s16* buf, u32 mask, VpCap* cap, s32 l, s32 r) {
    s16* f = buf + ((cap->head & mask) << 1);
    f[0] = (s16)(vp_sat27(l) >> 12);
    f[1] = (s16)(vp_sat27(r) >> 12);
    cap->head++;
    if (!(cap->filled >> 30)) cap->filled++;              // counted frame by frame, as a line's
}
static inline void vp_cap_done(VpCap* cap, u32 frames, u32 size) {
    (void)frames;
    if (cap->filled > size) cap->filled = size;
}

struct VpVoice {
    u32 active;
    u32 start;                  // de plek van het begin van het stuk in de buffer (telt door, modulo 2^32)
    u32 len;                    // de lengte van het stuk in frames, minder dan 2^19
    u32 phase;                  // de plek in het stuk, in 4096sten van een frame
    u32 rate;                   // de snelheid, Q12
    u32 reverse;
    s32 loops;                  // hoe vaak nog; -1 is eindeloos
    s32 gain, gain_loop;        // Q15; na elke keer maal gain_loop
    u32 att, rel;               // de flanken, in frames van het stuk
    u32 inv_att, inv_rel;       // 2^31 / att en 2^31 / rel
    s32 pan_l, pan_r;           // Q15
    s32 tag;
};

// De eerste vrije stem, of 0.
static inline VpVoice* vp_voice_free(VpVoice* v, int count) {
    for (int i = 0; i < count; ++i) if (!v[i].active) return &v[i];
    return 0;
}

// Een stem begint: een stuk van `len` frames dat `back` frames achter de schrijfplek begint. Antwoordt 0 (en begint
// niets) wanneer de buffer nog niet zo ver terug gevuld is.
static u32 __attribute__((noinline, unused)) vp_voice_start(VpVoice* v, const VpCap* cap, u32 back, u32 len, u32 rate, u32 att, u32 rel) {
    if (len < 16u) len = 16u;
    if (len > (1u << 19) - 1u) len = (1u << 19) - 1u;
    if (back < len) back = len;
    if (back + 2u > cap->filled) return 0;
    if (att > (len >> 1)) att = len >> 1;
    if (rel > (len >> 1)) rel = len >> 1;
    if (att < 1u) att = 1u;
    if (rel < 1u) rel = 1u;
    v->active = 1;
    v->start = cap->head - back;
    v->len = len;
    v->phase = 0;
    v->rate = rate;
    v->reverse = 0;
    v->loops = 1;
    v->gain = 32767;
    v->gain_loop = 32767;
    v->att = att;
    v->rel = rel;
    v->inv_att = vp_udiv(0x80000000u, att);
    v->inv_rel = vp_udiv(0x80000000u, rel);
    v->pan_l = v->pan_r = 23170;
    v->tag = 0;
    return 1;
}

// Een plek in het stereobeeld, 0 (links) tot 32767 (rechts), met gelijk vermogen.
static inline void vp_voice_pan(VpVoice* v, s32 pan) {
    u32 quarter = (u32)pan << 15;                                       // 0 tot een kwart omloop
    v->pan_l = vp_min(vp_sin(quarter + 0x40000000u) >> 12, 32767);
    v->pan_r = vp_min(vp_sin(quarter) >> 12, 32767);
}

// De omhullende van een stem op een plek in zijn stuk, maal zijn versterking: Q15.
static inline s32 vp_voice_level(const VpVoice* v, u32 phase) {
    u32 p = phase >> 12;
    s32 g = 32767;
    if (p < v->att) g = (s32)((p * v->inv_att) >> 16);                 // p < att, dus het product blijft onder 2^31
    else if (p + v->rel > v->len) g = p < v->len ? (s32)(((v->len - p) * v->inv_rel) >> 16) : 0;
    if (g > 32767) g = 32767;
    g = (((g * g) >> 15) * (98304 - 2 * g)) >> 15;                      // afgeronde flank: g^2 (3 - 2 g)
    if (g > 32767) g = 32767;
    return (g * v->gain) >> 15;
}

static inline void vp_voice_frame(const VpVoice* v, const s16* buf, u32 mask, u32 phase, s32* l, s32* r) {
    u32 p = phase >> 12;
    u32 at = v->reverse ? v->start + v->len - 1u - p : v->start + p;
    const s16* f = buf + ((at & mask) << 1);
    s32 a = f[0], b = f[1];
    if (v->rate != 4096u) {
        const s16* n = buf + (((v->reverse ? at - 1u : at + 1u) & mask) << 1);
        s32 frac = (s32)(phase & 0xfffu);
        a += ((n[0] - a) * frac) >> 12;
        b += ((n[1] - b) * frac) >> 12;
    }
    *l = a;
    *r = b;
}

// Een blok van een stem, opgeteld bij acc_l en acc_r (Q27).
static void __attribute__((noinline, unused)) vp_voice_render(VpVoice* v, const s16* buf, u32 mask, s32* acc_l, s32* acc_r, u32 frames) {
    if (!v->active) return;
    u32 end = v->len << 12, phase = v->phase, rate = v->rate;
    if (phase + frames * rate < end) {
        s32 g0 = vp_voice_level(v, phase), g1 = vp_voice_level(v, phase + frames * rate);
        s32 gl = (g0 * v->pan_l) >> 7, gr = (g0 * v->pan_r) >> 7;       // Q23, zodat de stap per frame nog iets is
        s32 dl = (((g1 * v->pan_l) >> 7) - gl) >> 6, dr = (((g1 * v->pan_r) >> 7) - gr) >> 6;
        for (u32 i = 0; i < frames; ++i) {
            s32 a, b;
            vp_voice_frame(v, buf, mask, phase, &a, &b);
            acc_l[i] += (a * (gl >> 8)) >> 3;
            acc_r[i] += (b * (gr >> 8)) >> 3;
            gl += dl;
            gr += dr;
            phase += rate;
        }
        v->phase = phase;
        return;
    }
    for (u32 i = 0; i < frames; ++i) {                                  // het blok waarin het stuk afloopt
        s32 a, b;
        vp_voice_frame(v, buf, mask, phase, &a, &b);
        s32 g = vp_voice_level(v, phase);
        acc_l[i] += (a * ((g * v->pan_l) >> 15)) >> 3;
        acc_r[i] += (b * ((g * v->pan_r) >> 15)) >> 3;
        phase += rate;
        if (phase >= end) {
            if (v->loops > 0) --v->loops;
            if (v->loops == 0) { v->active = 0; break; }
            phase -= end;
            v->gain = (v->gain * v->gain_loop) >> 15;
            if (v->gain < 49) { v->active = 0; break; }                 // onder 0.0015 is er niets meer te horen
        }
    }
    v->phase = phase;
}

#endif
