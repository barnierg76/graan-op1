// A hunt for clicks: a smooth tone through every algorithm while things change, and a look at the output for
// jumps. tests/clicks.py builds and runs it.
//
// The input is three sine waves. For every algorithm the program measures the sharpest bend in the output (its
// second difference) while the effect just runs, and again around each kind of change: another algorithm picked and
// picked back, the filter switched, the space switched, and the mix turned. It prints the worst bend of each change
// as so many times the steady one. An algorithm cuts and windows its grains itself, so its steady bend is its own
// nature; what counts is that a change adds nothing sharper.

#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <vector>

#include "build_r6e_card.h"

extern "C" void graan_process(const Op1fEffectBlock* now);
extern "C" void graan_frame(const Op1fFrame* now);
extern volatile unsigned graan_set[18];

extern "C" int op1f_paint_text(void*, int, int, const char*, unsigned, int) { return 0; }
extern "C" void op1f_paint_box(void*, int, int, int, int, unsigned) {}
extern "C" void op1f_paint_mask(void*, int, int, int, int, const unsigned char*, int, unsigned) {}
extern "C" int op1f_param_heard(const Op1fCard*, unsigned, unsigned, unsigned, int* out) { *out = 0; return 0; }
extern "C" void op1f_log(int, const char*, int, const char*, ...) {}
extern "C" int op1f_value_get(const Op1fCard*, unsigned, unsigned, const char*, char*, unsigned) { return OP1F_NO_FILE; }
extern "C" int op1f_value_set(const Op1fCard*, unsigned, unsigned, const char*, const char*) { return 0; }
static Op1fAsk asks[2];
extern "C" const Op1fCard op1f_card_graan = { 0x44524143, 64, 10, 3, "graan", graan_frame, 0, 0, 0, 0, 0, asks, 2 };

static const double SR = 44100.0;
enum { PLACE = 3, STATE_WORDS = 2 * 1024 * 1024 / 4, FILTER_ON = 1 << 23, SPACE_ON = 1 << 24 };
static const char* ALGORITHM[11] = { "weave", "steps", "stutter", "mist", "stairs", "pluck", "shuffle", "gate", "climb", "taps", "bend" };
static unsigned set_of(unsigned algorithm, unsigned more = 0) { return algorithm | (2u << 6) | (60u << 9) | (50u << 16) | (1u << 25) | more; }

struct Rig {
    std::vector<uint32_t> state;
    std::vector<int32_t> out;
    size_t at = 0;
    bool fresh = true;
    Rig() : state(STATE_WORDS, 0u) {}
    void run(double seconds, int mix) {
        size_t blocks = (size_t)(seconds * SR / 64);
        for (size_t b = 0; b < blocks; ++b) {
            int32_t l[64], r[64];
            for (int i = 0; i < 64; ++i, ++at) {
                double t = at / SR;
                double v = 0.12 * sin(2 * M_PI * 110.0 * t) + 0.09 * sin(2 * M_PI * 277.2 * t) + 0.07 * sin(2 * M_PI * 440.0 * t);
                l[i] = r[i] = (int32_t)lrint(v * 2147483647.0);
            }
            int v[4] = { 60, 60, 50, mix };
            Op1fEffectBlock blk = { 44, PLACE, 64, l, r, v, 1, fresh ? 1u : 0u, 60211200u, 0, state.data() };
            graan_process(&blk);
            fresh = false;
            out.insert(out.end(), l, l + 64);
        }
    }
    double bend(size_t from, size_t to) const {
        double worst = 0;
        for (size_t i = from < 2 ? 2 : from; i < to && i < out.size(); ++i) {
            double d = fabs((double)out[i] - 2.0 * out[i - 1] + (double)out[i - 2]) / 2147483648.0;
            if (d > worst) worst = d;
        }
        return worst;
    }
};

int main() {
    printf("%-12s %9s | %9s %7s %7s %7s   (the sharpest bend around a change, as times the steady one)\n", "algorithm", "steady", "algorithm", "filter", "space", "mix");
    double steady_of[11];
    for (int a = 0; a < 11; ++a) {                          // what each algorithm bends by itself
        Rig rig;
        graan_set[PLACE] = set_of((unsigned)a);
        rig.run(8.0, 100);
        steady_of[a] = fmax(rig.bend((size_t)(3.0 * SR), rig.out.size()), 1e-5);
    }
    for (int a = 0; a < 11; ++a) {
        Rig rig;
        int other = (a + 4) % 11;
        graan_set[PLACE] = set_of((unsigned)a);
        rig.run(4.0, 100);
        double steady = steady_of[a];

        size_t from = rig.out.size();
        for (int k = 0; k < 3; ++k) { graan_set[PLACE] = set_of((unsigned)other); rig.run(1.5, 100); graan_set[PLACE] = set_of((unsigned)a); rig.run(1.5, 100); }
        double change = rig.bend(from, rig.out.size()) / fmax(steady, steady_of[other]);

        from = rig.out.size();
        for (int k = 0; k < 4; ++k) { graan_set[PLACE] = set_of((unsigned)a, FILTER_ON); rig.run(0.5, 100); graan_set[PLACE] = set_of((unsigned)a); rig.run(0.5, 100); }
        double filter = rig.bend(from, rig.out.size()) / steady;

        from = rig.out.size();
        for (int k = 0; k < 4; ++k) { graan_set[PLACE] = set_of((unsigned)a, SPACE_ON); rig.run(0.7, 100); graan_set[PLACE] = set_of((unsigned)a); rig.run(0.7, 100); }
        double space = rig.bend(from, rig.out.size()) / steady;

        from = rig.out.size();
        for (int v = 0; v <= 200; ++v) rig.run(0.02, v <= 100 ? 100 - v : v - 100);
        double mix = rig.bend(from, rig.out.size()) / steady;

        printf("%-12s %9.5f | %9.1f %7.1f %7.1f %7.1f\n", ALGORITHM[a], steady, change, filter, space, mix);
    }
    return 0;
}
