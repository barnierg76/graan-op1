// vp_plate.h: the plate reverb of the BARNIR plug-ins (PlateReverb.h), in fixed point.
//
// A figure-of-eight tank with input diffusion. Three things keep it inside a block's time on the unit, where its
// first version took 87,000 cycles a block:
//   - the tank runs at half the sample rate, 22,050 Hz: two frames in make one frame for the tank, and what it
//     gives is drawn out over two frames again. The plug-in's reverb passes nothing above 9.5 kHz into the tank and
//     damps it further inside, so little is lost; the lines are half as long, for the same times;
//   - all thirteen lines lie in one ring behind one write index. Line k writes at (w + AT_k) and reads what it held
//     `back` frames ago at (w + AT_k - back): one mask for every read and write, and no counter a line;
//   - a block is done in two passes: first the tank's frames, one for every two frames of the block, then the mix
//     with the dry sound. Each pass is a short loop that keeps what it needs in the processor's registers.
// The reverb works at a quarter of the level, so that a long tail has room.
//
// Memory: VP_PL_WORDS words, of which the ring takes the first VP_PL_RING; they must be zero before the first block.
// vp_plate_clear does that a piece a block (clearing it all at once would take longer than a block may), and answers
// 1 once it is done.

#ifndef VP_PLATE_H
#define VP_PLATE_H

#include "vp.h"

struct VpPlate {
    u32 w;                      // the write index all lines share, in frames of the tank
    u32 cleared;                // how many words of the memory are zero
    u32 phase;                  // the slow modulation of the tank
    u32 odd;                    // 1 at the second frame of a pair
    s32 warm;                   // how far the input is let in, 0 to 32767: a reverb that starts takes its input in gently
    s32 held;                   // the first frame of the pair, waiting for the second
    s32 band, damp_l, damp_r, tank_l, tank_r, tank_lz;
    s32 out_l[2], out_r[2];     // what the tank gave last, and before that
};

static inline void vp_plate_begin(VpPlate* p) {
    p->w = p->cleared = p->phase = p->odd = 0;
    p->warm = 0;
    p->held = p->band = p->damp_l = p->damp_r = p->tank_l = p->tank_r = p->tank_lz = 0;
    p->out_l[0] = p->out_l[1] = p->out_r[0] = p->out_r[1] = 0;
}

static u32 __attribute__((noinline, unused)) vp_plate_clear(VpPlate* p, s32* mem) {
    enum { STEP = 2731 };                                  // six blocks for the ring, as the reverb has always taken to begin
    if (p->cleared >= (u32)VP_PL_RING) return 1;
    u32 end = p->cleared + (u32)STEP > (u32)VP_PL_RING ? (u32)VP_PL_RING : p->cleared + (u32)STEP;
    for (u32 i = p->cleared; i < end; ++i) mem[i] = 0;
    p->cleared = end;
    return 0;
}

// The frame a line held `back` frames ago, and the frame it holds now.
#define VP_PL_READ(name, back) mem[(w + (u32)VP_PL_##name##_AT - (u32)(back)) & (u32)VP_PL_MASK]
#define VP_PL_NOW(name) mem[(w + (u32)VP_PL_##name##_AT) & (u32)VP_PL_MASK]

// What moves once a block: the tank's slow modulation, as whole frames and a fraction.
struct VpPlateTurn { u32 mod_back; s32 mod_frac, decay, damp, warm_step; };

// One frame of the tank: `pair` in, the two sides out. Everything it remembers is in `p`, read and written by the
// caller around the loop.
#define VP_PL_TANK(pair, out_l, out_r)                                                                              \
    {                                                                                                               \
        s32 x = VP_PL_READ(PRE, VP_PL_PRE);                                                                         \
        s32 in_ = (pair);                                                                                           \
        if (turn.warm_step) { warm = vp_min(warm + turn.warm_step, 32767); in_ = vp_mq15(in_, warm); }              \
        VP_PL_NOW(PRE) = in_;                                                                                       \
        x = vp_lp(&band, x, VP_PL_BAND_A);                                                                          \
        s32 d, v;                                                                                                   \
        /* four input allpasses: v = in + g d; out = d - g v, with g 0.75, 0.75, 0.625, 0.625 */                    \
        d = VP_PL_READ(IN0, VP_PL_IN0); v = x + d - (d >> 2); VP_PL_NOW(IN0) = v; x = d - (v - (v >> 2));           \
        d = VP_PL_READ(IN1, VP_PL_IN1); v = x + d - (d >> 2); VP_PL_NOW(IN1) = v; x = d - (v - (v >> 2));           \
        d = VP_PL_READ(IN2, VP_PL_IN2); v = x + (d >> 1) + (d >> 3); VP_PL_NOW(IN2) = v; x = d - ((v >> 1) + (v >> 3)); \
        d = VP_PL_READ(IN3, VP_PL_IN3); v = x + (d >> 1) + (d >> 3); VP_PL_NOW(IN3) = v; x = d - ((v >> 1) + (v >> 3)); \
        /* the left half of the tank. Its first allpass (g -0.7) reads just behind its own write place, moved by */ \
        /* the modulation: that is how the plug-in has it, and it is part of its sound. */                          \
        s32 t = x + vp_mq15(tank_r, turn.decay);                                                                    \
        s32 a = VP_PL_READ(AP1L, 1u + turn.mod_back), b = VP_PL_READ(AP1L, 2u + turn.mod_back);                     \
        d = a + vp_mq15(b - a, turn.mod_frac);                                                                      \
        v = t - vp_mq15(d, 22938);                                                                                  \
        VP_PL_NOW(AP1L) = v;                                                                                        \
        t = d + vp_mq15(v, 22938);                                                                                  \
        s32 out = VP_PL_READ(D1L, VP_PL_D1L);                                                                       \
        VP_PL_NOW(D1L) = t;                                                                                         \
        t = vp_mq15(vp_lp(&damp_l, out, turn.damp), turn.decay);                                                    \
        d = VP_PL_READ(AP2L, VP_PL_AP2L); v = t + (d >> 1); VP_PL_NOW(AP2L) = v; t = d - (v >> 1);                  \
        tank_l = VP_PL_READ(D2L, VP_PL_D2L);                                                                        \
        VP_PL_NOW(D2L) = vp_clamp(t, -0x3fffffff, 0x3fffffff);                                                      \
        /* the right half */                                                                                        \
        t = x + vp_mq15(tank_lz, turn.decay);                                                                       \
        a = VP_PL_READ(AP1R, 1u + turn.mod_back); b = VP_PL_READ(AP1R, 2u + turn.mod_back);                         \
        d = a + vp_mq15(b - a, turn.mod_frac);                                                                      \
        v = t - vp_mq15(d, 22938);                                                                                  \
        VP_PL_NOW(AP1R) = v;                                                                                        \
        t = d + vp_mq15(v, 22938);                                                                                  \
        out = VP_PL_READ(D1R, VP_PL_D1R);                                                                           \
        VP_PL_NOW(D1R) = t;                                                                                         \
        t = vp_mq15(vp_lp(&damp_r, out, turn.damp), turn.decay);                                                    \
        d = VP_PL_READ(AP2R, VP_PL_AP2R); v = t + (d >> 1); VP_PL_NOW(AP2R) = v; t = d - (v >> 1);                  \
        tank_r = VP_PL_READ(D2R, VP_PL_D2R);                                                                        \
        VP_PL_NOW(D2R) = vp_clamp(t, -0x3fffffff, 0x3fffffff);                                                      \
        tank_lz = tank_l;                                                                                           \
        s32 sl = VP_PL_READ(D1R, VP_PL_T_D1R_A) + VP_PL_READ(D1R, VP_PL_T_D1R_B) - VP_PL_READ(AP2R, VP_PL_T_AP2R_A) + VP_PL_READ(D2R, VP_PL_T_D2R_A) \
               - VP_PL_READ(D1L, VP_PL_T_D1L_A) - VP_PL_READ(AP2L, VP_PL_T_AP2L_A) - VP_PL_READ(D2L, VP_PL_T_D2L_A); \
        s32 sr = VP_PL_READ(D1L, VP_PL_T_D1L_B) + VP_PL_READ(D1L, VP_PL_T_D1L_C) - VP_PL_READ(AP2L, VP_PL_T_AP2L_B) + VP_PL_READ(D2L, VP_PL_T_D2L_B) \
               - VP_PL_READ(D1R, VP_PL_T_D1R_C) - VP_PL_READ(AP2R, VP_PL_T_AP2R_B) - VP_PL_READ(D2R, VP_PL_T_D2R_B); \
        /* 0.6 of the sum, back from a quarter to the whole, held */                                                \
        (out_l) = (s32)((u32)vp_clamp(vp_mq15(sl, 19661), -0x0fffffff, 0x0fffffff) << 2);                           \
        (out_r) = (s32)((u32)vp_clamp(vp_mq15(sr, 19661), -0x0fffffff, 0x0fffffff) << 2);                           \
        ++w;                                                                                                        \
    }

// One block. `left` and `right` are Q31 and are changed in place: each side becomes side x dry + reverb x wet
// (dry and wet in Q15). decay is Q15 (0.45 to 0.92 in the plug-in), damp a one-pole coefficient (VP_PL_DAMP).
static void __attribute__((noinline, unused)) vp_plate_run(VpPlate* p, s32* mem, int* left, int* right, u32 frames, s32 decay, s32 damp, s32 dry, s32 wet) {
    p->phase += VP_PL_MOD_INC;
    u32 mod = (u32)((vp_abs(vp_sin(p->phase)) >> 15) * VP_PL_MOD_DEPTH) >> 4;      // the depth is in sixteenths of a frame; here in 4096ths
    VpPlateTurn turn;
    turn.mod_back = mod >> 12;
    turn.mod_frac = (s32)((mod & 0xfffu) << 3);
    turn.decay = decay;
    turn.damp = damp;
    turn.warm_step = p->warm < 32767 ? 64 : 0;                                      // full after 512 frames of the tank, 23 ms
    u32 w = p->w;
    s32 warm = p->warm, band = p->band, damp_l = p->damp_l, damp_r = p->damp_r;
    s32 tank_l = p->tank_l, tank_r = p->tank_r, tank_lz = p->tank_lz;

    if (!p->odd && !(frames & 1u) && frames <= (u32)VP_FRAMES) {
        // The usual block: an even count of frames, beginning on the first of a pair.
        s32 tl[VP_FRAMES / 2 + 2], tr[VP_FRAMES / 2 + 2];               // what the tank gave: two from before, then one a pair
        u32 pairs = frames >> 1;
        tl[0] = p->out_l[1]; tl[1] = p->out_l[0];
        tr[0] = p->out_r[1]; tr[1] = p->out_r[0];
        for (u32 j = 0; j < pairs; ++j) {
            s32 first = (vp_in(left[2 * j]) >> 3) + (vp_in(right[2 * j]) >> 3);
            s32 second = (vp_in(left[2 * j + 1]) >> 3) + (vp_in(right[2 * j + 1]) >> 3);
            VP_PL_TANK((first >> 1) + (second >> 1), tl[j + 2], tr[j + 2])
        }
        // the first of a pair hears halfway between the tank's last two, the second the last
        for (u32 j = 0; j < pairs; ++j) {
            s32 l = vp_in(left[2 * j]), r = vp_in(right[2 * j]);
            left[2 * j] = vp_out(vp_mq15(l, dry) + vp_mq15((tl[j] >> 1) + (tl[j + 1] >> 1), wet));
            right[2 * j] = vp_out(vp_mq15(r, dry) + vp_mq15((tr[j] >> 1) + (tr[j + 1] >> 1), wet));
            l = vp_in(left[2 * j + 1]); r = vp_in(right[2 * j + 1]);
            left[2 * j + 1] = vp_out(vp_mq15(l, dry) + vp_mq15(tl[j + 1], wet));
            right[2 * j + 1] = vp_out(vp_mq15(r, dry) + vp_mq15(tr[j + 1], wet));
        }
        p->out_l[1] = tl[pairs]; p->out_l[0] = tl[pairs + 1];
        p->out_r[1] = tr[pairs]; p->out_r[0] = tr[pairs + 1];
    } else {
        // Any other block, frame by frame.
        u32 odd = p->odd;
        s32 held = p->held;
        s32 now_l = p->out_l[0], was_l = p->out_l[1], now_r = p->out_r[0], was_r = p->out_r[1];
        for (u32 i = 0; i < frames; ++i) {
            s32 l = vp_in(left[i]), r = vp_in(right[i]);
            s32 in = (l >> 3) + (r >> 3);
            s32 wl, wr;
            if (!odd) {
                held = in;
                wl = (was_l >> 1) + (now_l >> 1);
                wr = (was_r >> 1) + (now_r >> 1);
                odd = 1;
            } else {
                odd = 0;
                wl = now_l;
                wr = now_r;
                s32 next_l, next_r;
                VP_PL_TANK((held >> 1) + (in >> 1), next_l, next_r)
                was_l = now_l; was_r = now_r;
                now_l = next_l; now_r = next_r;
            }
            left[i] = vp_out(vp_mq15(l, dry) + vp_mq15(wl, wet));
            right[i] = vp_out(vp_mq15(r, dry) + vp_mq15(wr, wet));
        }
        p->odd = odd; p->held = held;
        p->out_l[0] = now_l; p->out_l[1] = was_l; p->out_r[0] = now_r; p->out_r[1] = was_r;
    }
    p->w = w; p->warm = warm;
    p->band = band; p->damp_l = damp_l; p->damp_r = damp_r;
    p->tank_l = tank_l; p->tank_r = tank_r; p->tank_lz = tank_lz;
}

#endif
