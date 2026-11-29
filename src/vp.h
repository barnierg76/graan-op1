// vp.h: de gedeelde fixed-point bouwstenen van de BARNIR-packs voor de OP-1 Field (open-field).
//
// De audiocode van een pack draait in de firmware van het apparaat, op een Blackfin zonder bibliotheek erachter.
// Daar gelden de regels van open-field (docs/level-6.md en level-8.md), en alles hier houdt zich eraan:
//   geen floating point; geen deling of rest door iets anders dan een macht van twee; geen vermenigvuldiging in 64 bits;
//   geen malloc, memcpy of memset; niets op de stack dat groter is dan een paar woorden; elke som begrensd op vol.
// Wat op de pc een sinus, tanh of macht is, komt uit de tabellen van tools/gen_tables.py (vp_tables.h).
//
// Het werkformaat is Q27 in 32 bits: 1.0 is 2^27, dus er is 16 keer (24 dB) ruimte boven vol voordat iets omslaat.
// Een blok van het apparaat is Q31; vp_in haalt een frame binnen en vp_out zet het begrensd terug.
// De samplefrequentie van een effect is 44.100 Hz, een blok is 64 frames.

#ifndef VP_H
#define VP_H

#include "build_r6e_card.h"
#include "vp_tables.h"

typedef int s32;
typedef unsigned int u32;
typedef short s16;
typedef unsigned short u16;

enum { VP_Q = 27, VP_ONE = 1 << 27, VP_FRAMES = 64, VP_SR = 44100, VP_BLOCK_LEVEL_8 = 44 };

static inline s32 vp_clamp(s32 v, s32 lo, s32 hi) { return v < lo ? lo : v > hi ? hi : v; }
static inline s32 vp_abs(s32 v) { return v < 0 ? -v : v; }
static inline s32 vp_max(s32 a, s32 b) { return a > b ? a : b; }
static inline s32 vp_min(s32 a, s32 b) { return a < b ? a : b; }

// x maal c / 32768, c van -32768 tot 32767: twee vermenigvuldigingen van 16 bits, niets loopt over.
//
// On the unit this is written out for the Blackfin's own 16-bit multiplier (one cycle each): the upper half of x,
// signed, times c, and the lower half, unsigned, times c (the mixed form). The compiler, left to itself, makes two
// multiplies of 32 bits of it and passes the sum through its address registers. Both forms give the same bits for
// every c from -32768 to 32767; the PC test stops on a c outside that.
#if defined(__bfin__) && !defined(VP_MQ15_PLAIN)
static inline s32 vp_mq15(s32 x, s32 c) {
    s32 top, low;
    __asm__("%0 = %d2 * %h3 (IS); %1 = %h3 * %h2 (IS,M); %1 >>>= 15; %0 <<= 1; %0 = %0 + %1;"
            : "=&d"(top), "=&W"(low) : "d"(x), "d"(c));
    return top;
}
#else
#if defined(OP1F_HOST)
extern "C" void abort(void);
#endif
static inline s32 vp_mq15(s32 x, s32 c) {
#if defined(OP1F_HOST)
    if (c < -32768 || c > 32767) abort();
#endif
    return (s32)((u32)((x >> 16) * c) << 1) + (((s32)(x & 0xffff) * c) >> 15);
}
#endif

// x maal g / 65536, g van 0 tot 65536.
static inline s32 vp_mu16(s32 x, u32 g) {
    return (x >> 16) * (s32)g + (s32)(((u32)(x & 0xffff) * g) >> 16);
}

// lo + (hi - lo) x t, t in Q15 (0 tot 32767); hi - lo hoogstens 16 bits breed in gebruik met vp_mq15.
static inline s32 vp_map(s32 t, s32 lo, s32 hi) { return lo + vp_mq15(hi - lo, t); }

// Een frame binnen (Q31 naar Q27) en buiten (begrensd op vol, Q27 naar Q31).
static inline s32 vp_in(s32 x) { return x >> 4; }
static inline s32 vp_sat27(s32 x) { return vp_clamp(x, -(VP_ONE - 1), VP_ONE - 1); }
static inline s32 vp_out(s32 x) { return (s32)((u32)vp_sat27(x) << 4); }

// droog + (nat - droog) x mix, begrensd, terug naar Q31. mix in Q15.
static inline s32 vp_mixed(s32 dry, s32 wet, s32 mix) { return mix >= 32767 ? vp_out(wet) : vp_out(dry + vp_mq15(vp_sat27(wet) - dry, mix)); }

// tanh in Q27. Boven 4.0 is het 1 (tanh(4) = 0.9993). The table holds both signs, from -4 to 4.
static inline s32 vp_tanh(s32 x) {
    u32 m = (u32)(vp_clamp(x, -4 * VP_ONE, 4 * VP_ONE - 1) + 4 * VP_ONE);       // 0 to 2^30 - 1
    const int* t = VP_TANH + (m >> 21);
    s32 a = t[0];
    return a + (((t[1] - a) * (s32)((m >> 12) & 511u)) >> 9);
}

// sin in Q27 van een fase waarvan 2^32 een hele omloop is.
static inline s32 vp_sin(u32 phase) {
    u32 i = phase >> 24;
    s32 a = VP_SIN[i];
    return a + (((VP_SIN[i + 1] - a) * (s32)((phase >> 15) & 511u)) >> 9);
}

// Een tabel over een knop: p is de knop van 0 tot 100 in 256sten (0 tot 25600), de tabel heeft 102 waarden.
static inline s32 vp_tab(const int* t, u32 p) {
    u32 i = p >> 8;
    s32 a = t[i];
    return a + vp_mq15(t[i + 1] - a, (s32)((p & 255u) << 7));
}
static inline u32 vp_tabu(const unsigned* t, u32 p) {
    u32 i = p >> 8;
    u32 a = t[i], b = t[i + 1];
    return b >= a ? a + (u32)vp_mq15((s32)(b - a), (s32)((p & 255u) << 7)) : a - (u32)vp_mq15((s32)(a - b), (s32)((p & 255u) << 7));
}

// De coefficient van een eenpolig laagdoorlaat (Q15) en tan(pi f / sr) (Q20) op het frequentieraster; idx in 256sten.
static inline s32 vp_lpc(s32 idx) {
    idx = vp_clamp(idx, 0, 128 << 8);
    return vp_tab(VP_LPC, (u32)idx);
}
static inline s32 vp_tang(s32 idx) {
    idx = vp_clamp(idx, 0, 128 << 8);
    u32 i = (u32)idx >> 8;
    s32 a = VP_TANG[i];
    return a + vp_mq15(VP_TANG[i + 1] - a, (s32)(((u32)idx & 255u) << 7));
}

// Een deling voor wie er echt een nodig heeft, blok voor blok en nooit per frame: 32 stappen schuiven en aftrekken.
static u32 __attribute__((noinline, unused)) vp_udiv(u32 n, u32 d) {
    if (d == 0) return 0xffffffffu;
    u32 q = 0, r = 0;
    for (int i = 0; i < 32; ++i) {
        r = (r << 1) | (n >> 31);
        n <<= 1;
        q <<= 1;
        if (r >= d) { r -= d; q |= 1u; }
    }
    return q;
}

// Een versterking boven 1, begrensd: x maal g, g in Q11 (1.0 = 2048, tot 512 keer), nooit verder dan 8.0.
struct VpGain { s32 c, sh, lim; };
static inline void vp_gain_set(VpGain* g, u32 g_q11) {
    s32 sh = 0;
    while ((g_q11 >> sh) > 32767u) ++sh;
    g->c = (s32)(g_q11 >> sh);
    g->sh = sh + 4;
    g->lim = 0x3fffffff >> (sh + 4);
}
static inline s32 vp_gain(s32 x, const VpGain* g) {
    return (s32)((u32)vp_clamp(vp_mq15(x, g->c), -g->lim, g->lim) << g->sh);
}

// The same gain, moving evenly from one value to another over a block of 64 frames, so that a turned knob makes no steps.
struct VpGainRamp { s32 g, step, sh, lim; };
static inline void vp_gain_ramp_set(VpGainRamp* r, u32 from_q11, u32 to_q11) {
    u32 most = from_q11 > to_q11 ? from_q11 : to_q11;
    s32 sh = 0;
    while ((most >> sh) > 32767u) ++sh;
    r->g = (s32)from_q11;
    r->step = ((s32)to_q11 - (s32)from_q11) >> 6;
    r->sh = sh;
    r->lim = 0x3fffffff >> (sh + 4);
}
static inline s32 vp_gain_ramp(s32 x, VpGainRamp* r) {
    r->g += r->step;
    return (s32)((u32)vp_clamp(vp_mq15(x, r->g >> r->sh), -r->lim, r->lim) << (r->sh + 4));
}

// xorshift32, als in de plug-in.
struct VpRng { u32 s; };
static inline u32 vp_rnd(VpRng* r) {
    u32 s = r->s ? r->s : 0x9E3779B9u;
    s ^= s << 13; s ^= s >> 17; s ^= s << 5;
    r->s = s;
    return s;
}
static inline s32 vp_rnd15(VpRng* r) { return (s32)(vp_rnd(r) >> 17); }                 // 0 tot 32767
static inline s32 vp_rnd_bipolar(VpRng* r) { return (s32)(vp_rnd(r) >> 16) - 32768; }   // -32768 tot 32767

// Eenpolig laagdoorlaat: z volgt in met coefficient a (Q15).
static inline s32 vp_lp(s32* z, s32 in, s32 a) { *z += vp_mq15(in - *z, a); return *z; }

// Gelijkstroomblok: y = x - x1 + 0.998 y1.
struct VpDc { s32 x1, y1; };
static inline s32 vp_dc(VpDc* d, s32 in) {
    s32 y = in - d->x1 + d->y1 - (d->y1 >> 9);
    d->x1 = in;
    d->y1 = y;
    return y;
}

// Omhullende: volgt de grootte met een aanval en een afval als verschuiving (tijdconstante 2^shift frames).
static inline s32 vp_env(s32* e, s32 in, int attack, int release) {
    s32 a = vp_abs(in);
    s32 d = a - *e;
    *e += d > 0 ? d >> attack : d >> release;
    return *e;
}

// State-variable filter (TPT, Zavalishin) met alle drie de uitgangen. De coefficienten komen blok voor blok uit
// vp_svf_set: g = tan(pi f / sr) in Q20, k = 1 / Q in Q13.
struct VpSvfCoef { s32 a1, a2c, a2s, gc, gs, k; };
struct VpSvf { s32 ic1, ic2; };
static inline s32 vp_mul_q20(s32 x, s32 c, s32 sh) { return (s32)((u32)vp_mq15(x, c) << sh); }
static void __attribute__((noinline, unused)) vp_svf_set(VpSvfCoef* c, s32 g_q20, s32 k_q13) {
    // D = 1 + g (g + k), in Q16; a1 = 1 / D in Q15; a2 = g a1 in Q20.
    u32 g16 = (u32)g_q20 >> 4, k16 = (u32)k_q13 << 3;
    u32 sum = g16 + k16;                                             // tot ongeveer 10 x 65536
    u32 gg = ((g16 >> 4) * (sum >> 4)) >> 8;                         // g (g + k) in Q16
    u32 d16 = 65536u + gg;
    u32 a1 = vp_udiv(0x80000000u, d16);                              // Q15
    if (a1 > 32767u) a1 = 32767u;
    u32 a2 = (((u32)g_q20 >> 5) * a1) >> 10;                         // Q20; g a1 is hoogstens 0.5
    c->a1 = (s32)a1;
    if (a2 < (1u << 20)) { c->a2c = (s32)(a2 >> 5); c->a2s = 0; } else { c->a2c = (s32)(a2 >> 8); c->a2s = 3; }
    if ((u32)g_q20 < (1u << 20)) { c->gc = g_q20 >> 5; c->gs = 0; } else { c->gc = g_q20 >> 8; c->gs = 3; }
    c->k = k_q13;
}
static inline void vp_svf(VpSvf* s, const VpSvfCoef* c, s32 in, s32* lp, s32* bp, s32* hp) {
    const s32 lim = 0x3fffffff;
    s32 v3 = in - s->ic2;
    s32 v1 = vp_mq15(s->ic1, c->a1) + vp_mul_q20(v3, c->a2c, c->a2s);
    s32 v2 = s->ic2 + vp_mul_q20(v1, c->gc, c->gs);
    s->ic1 = vp_clamp(2 * v1 - s->ic1, -lim, lim);
    s->ic2 = vp_clamp(2 * v2 - s->ic2, -lim, lim);
    *lp = v2;
    *bp = v1;
    *hp = in - (s32)((u32)vp_mq15(v1, c->k) << 2) - v2;
}

// Een vertragingslijn van 32 bits, een macht van twee lang. Lezen `d` frames achter het laatst geschreven frame,
// d in 4096sten, lineair geinterpoleerd; wat ouder is dan de lijn sinds zijn begin (`filled`) is stilte.
struct VpLine { u32 w, filled; };
static inline void vp_line_write(s32* buf, u32 mask, VpLine* line, s32 v) {
    buf[line->w & mask] = v;
    line->w++;
    if (!(line->filled >> 30)) line->filled++;            // counted frame by frame: a read comes to life on the very frame its line reaches it
}
static inline s32 vp_line_read(const s32* buf, u32 mask, const VpLine* line, u32 d_q12) {
    u32 di = d_q12 >> 12;
    if (di + 2u > line->filled) return 0;
    u32 j = (line->w - 2u - di) & mask;                   // the older of the two; the newer lies behind it but at the line's end
    const s32* p = buf + j;
    s32 b = p[0], a = j != mask ? p[1] : buf[0];
    return a + vp_mq15(b - a, (s32)((d_q12 & 0xfffu) << 3));
}
// Hetzelfde, met de vierpunts-Hermite van de plug-ins: voor een lijn die het hele geluid draagt (vibrato, band),
// waar lineair interpoleren het hoog hoorbaar dof maakt.
static inline s32 vp_line_read_h(const s32* buf, u32 mask, const VpLine* line, u32 d_q12) {
    u32 di = d_q12 >> 12;
    if (di + 3u > line->filled) return 0;
    u32 i = line->w - 1u - di, j = (i - 2u) & mask;
    s32 x0, x1, x2, xm1;
    if (di && j + 3u <= mask) {                           // the four lie side by side: one place worked out, four reads
        const s32* p = buf + j;
        x2 = p[0]; x1 = p[1]; x0 = p[2]; xm1 = p[3];
    } else {                                              // across the line's end, or at its newest frame
        x0 = buf[i & mask]; x1 = buf[(i - 1u) & mask]; x2 = buf[j];
        xm1 = di ? buf[(i + 1u) & mask] : x0;
    }
    s32 t = (s32)((d_q12 & 0xfffu) << 3);
    s32 c = (x1 - xm1) >> 1;
    s32 w = x0 - x1;
    s32 a = w + c + ((x2 - x0) >> 1);
    s32 b = w + a;
    return vp_mq15(vp_mq15(vp_mq15(a, t) - b, t) + c, t) + x0;
}
static inline void vp_line_done(VpLine* line, u32 frames, u32 size) {
    (void)frames;
    if (line->filled > size) line->filled = size;
}

// Een toevallige wandeling, blok voor blok: om de zoveel frames een nieuw doel tussen -1 en 1, waar de waarde
// langzaam naartoe schuift (de wow en flutter van band). De waarde is Q15.
struct VpWalk { s32 value, target, count; VpRng rng; };
static inline s32 vp_walk(VpWalk* w, s32 interval, u32 frames) {
    w->count -= (s32)frames;
    if (w->count <= 0) {
        w->count = vp_mq15(interval, 19661) + vp_mq15(interval, vp_mq15(26214, vp_rnd15(&w->rng)));   // interval x (0.6 + 0.8 toeval)
        if (w->count < (s32)frames) w->count = (s32)frames;
        w->target = vp_rnd_bipolar(&w->rng);
    }
    // de stap per frame is 2 / interval; per blok dus frames x 2 x 32768 / interval, zonder deling benaderd
    s32 slew = (s32)vp_udiv((u32)frames * 65536u, (u32)(interval > 0 ? interval : 1));
    if (slew < 1) slew = 1;
    w->value += vp_clamp(w->target - w->value, -slew, slew);
    return w->value;
}

// De knoppen van een effect met een soort en drie waarden: soort, A, B en mix. A, B en mix worden blok voor blok
// gladgestreken (in 256sten van de knop, 0 tot 25600), zodat een LFO of een draai geen trapjes maakt.
struct VpKnobs { u32 type; s32 a, b, mix; };
// Antwoordt 1 wanneer het effect opnieuw moet beginnen: vers, of een andere soort.
static inline u32 vp_knobs(VpKnobs* k, const int* v, u32 fresh, u32 types) {
    u32 type = (u32)vp_clamp(v[0], 1, (s32)types);
    s32 a = vp_clamp(v[1], 0, 100) << 8, b = vp_clamp(v[2], 0, 100) << 8, mix = vp_clamp(v[3], 0, 100) << 8;
    if (fresh || type != k->type) {
        k->type = type; k->a = a; k->b = b; k->mix = mix;
        return 1;
    }
    k->a += (a - k->a + (a > k->a ? 15 : 0)) >> 4;        // a time constant of sixteen blocks, 23 ms: a turn makes no steps
    k->b += (b - k->b + (b > k->b ? 15 : 0)) >> 4;
    k->mix += (mix - k->mix + (mix > k->mix ? 15 : 0)) >> 4;
    return 0;
}
// Een knop in 256sten als breuk in Q15 (0 tot 32767).
static inline s32 vp_q15(s32 knob_q8) { return vp_min((knob_q8 * 5243) >> 12, 32767); }

// De lengte van een kwartnoot in frames uit de `period` van een blok (een 96ste van een tel maal 2^18), zonder deling.
static inline u32 vp_beat(u32 period) {
    if (period > 1400000000u) period = 1400000000u;       // trager dan 5 tellen per minuut bestaat hier niet
    u32 b = (period * 3u) >> 13;
    return b < 64u ? 64u : b;
}

#endif
