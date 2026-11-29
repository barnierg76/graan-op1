// De pc-test van Graan: dezelfde bronnen als op de OP-1, hier met de compiler van de pc gebouwd (OP1F_HOST) en
// blok voor blok aangeroepen zoals de base dat doet. tests/run.py bouwt en draait dit met controles aan: een
// overloop in de rekenkunde of een index buiten een tabel stopt de test, en schrijven buiten het werkgeheugen valt op.
//
// Per effect en per soort:
//   - stilte erin geeft stilte eruit;
//   - bij mix 0 komt het geluid eruit zoals het erin ging (op de onderste vier bits na);
//   - een hard signaal met de knoppen in alle hoeken, bewegend en op drie tempo's laat niets omslaan en blijft
//     binnen redelijke grenzen van niveau;
//   - muziek erin geeft bij mix 100 ook echt iets (het effect doet wat).
// Met --render <map> schrijft het van elke soort een WAV om te beluisteren.

#include <cmath>
#include <cstdarg>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <vector>

#include "build_r6e_card.h"

extern "C" void graan_process(const Op1fEffectBlock* now);
extern "C" void graan_frame(const Op1fFrame* now);
extern "C" void graan_shown(unsigned where, unsigned how);
extern "C" void graan_changed(unsigned where, unsigned which, unsigned how);
extern "C" int graan_input(const Op1fInput* event);
extern volatile unsigned graan_set[18];
// A word of settings: the algorithm, its variation, the time an eighth, the filter at 60 and the space at 40, both off.
static unsigned set_of(unsigned algorithm, unsigned variation, unsigned more = 0) { return algorithm | (variation << 4) | (2u << 6) | (60u << 9) | (40u << 16) | (1u << 25) | more; }
enum { FILTER_ON = 1 << 23, SPACE_ON = 1 << 24 };

// ---- wat de base op het apparaat levert, hier nagemaakt
static int heard[4] = { 6, 50, 50, 100 };
static int painted;
extern "C" int op1f_paint_text(void*, int, int, const char* text, unsigned, int scale) { ++painted; return (int)(6 * strlen(text) - 1) * scale; }
extern "C" int op1f_param_heard(const Op1fCard*, unsigned, unsigned, unsigned index, int* out) { *out = heard[index & 3]; return 0; }
extern "C" void op1f_log(int, const char*, int, const char*, ...) {}
extern "C" void op1f_paint_box(void*, int, int, int, int, unsigned) { ++painted; }
extern "C" void op1f_paint_mask(void*, int, int, int, int, const unsigned char*, int, unsigned) { ++painted; }
// The base's store of kept values: one text a key for the place under test.
#include <map>
static std::map<std::string, std::string> kept;
static int not_now;                 // so many calls answer OP1F_NOT_NOW first, as the base does around a load
static std::string kept_name(unsigned where, unsigned which, const char* key) { return std::to_string(where) + "/" + std::to_string(which) + "/" + key; }
extern "C" int op1f_value_get(const Op1fCard*, unsigned where, unsigned which, const char* key, char* out, unsigned room) {
    if (not_now > 0) { --not_now; return OP1F_NOT_NOW; }
    auto it = kept.find(kept_name(where, which, key));
    if (it == kept.end()) return OP1F_NO_FILE;
    if (it->second.size() + 1 > room) return OP1F_TOO_LARGE;
    strcpy(out, it->second.c_str());
    return (int)it->second.size();
}
extern "C" int op1f_value_set(const Op1fCard*, unsigned where, unsigned which, const char* key, const char* text) {
    if (not_now > 0) { --not_now; return OP1F_NOT_NOW; }
    kept[kept_name(where, which, key)] = text;
    return 0;
}

enum { STATE_BYTES = 4096 + 4 * (1 << 18) + 4 * (1 << 13) + 4 * 21888 };     // GRAAN_BYTES of graan.h, and `state_bytes` of the recipe
struct Effect { const char* name; void (*process)(const Op1fEffectBlock*); unsigned bytes; int types; const char* algo[3]; };
static const Effect EFFECTS[4] = {
    { "loops", graan_process, STATE_BYTES, 12, { "weave", "steps", "stutter" } },
    { "grains", graan_process, STATE_BYTES, 12, { "mist", "stairs", "pluck" } },
    { "cuts", graan_process, STATE_BYTES, 12, { "shuffle", "gate", "climb" } },
    { "echoes", graan_process, STATE_BYTES, 8, { "taps", "bend", "" } },
};

static Op1fAsk asks[2];
extern "C" const Op1fCard op1f_card_graan = { 0x44524143, 64, 10, 2, "graan", graan_frame, 0, 0, 0, 0, 0, asks, 2 };

static const double SR = 44100.0;
static const unsigned PERIOD_120 = 60211200u;       // een 96ste van een tel maal 2^18 bij 120 tellen per minuut

// ---- signalen
typedef std::vector<int32_t> Buf;
struct Stereo { Buf l, r; };

static int32_t q31(double x) { x = x < -1.0 ? -1.0 : x > 0.9999999 ? 0.9999999 : x; return (int32_t)lrint(x * 2147483647.0); }

// Een muzikaal testsignaal: een paar gebroken akkoorden van zaagtand met een filter-achtige uitsterving, een basnoot
// en een tik op elke tel, 120 tellen per minuut. Niets bijzonders, maar genoeg om een effect te horen werken.
static Stereo music(double seconds) {
    size_t n = (size_t)(seconds * SR);
    Stereo s; s.l.resize(n); s.r.resize(n);
    static const int CHORDS[4][4] = { { 57, 60, 64, 69 }, { 53, 57, 60, 65 }, { 55, 59, 62, 67 }, { 52, 55, 59, 64 } };
    double beat = SR * 0.5;
    unsigned seed = 12345;
    for (size_t i = 0; i < n; ++i) {
        double t = (double)i;
        int bar = (int)(t / (beat * 4)) & 3;
        double in_eighth = fmod(t, beat / 2) / SR;
        int step = (int)(t / (beat / 2)) & 7;
        static const int ORDER[8] = { 0, 1, 2, 3, 2, 1, 3, 2 };
        double hz = 440.0 * pow(2.0, (CHORDS[bar][ORDER[step]] - 69) / 12.0);
        double ph = fmod(t * hz / SR, 1.0);
        double pluck = (2.0 * ph - 1.0) * 0.5 + sin(2 * M_PI * ph) * 0.5;
        pluck *= exp(-in_eighth * 9.0) * 0.5;
        double in_bar = fmod(t, beat * 4) / SR;
        double bass = sin(2 * M_PI * t * (hz = 440.0 * pow(2.0, (CHORDS[bar][0] - 24 - 69) / 12.0)) / SR) * exp(-in_bar * 1.2) * 0.35;
        double in_beat = fmod(t, beat) / SR;
        seed = seed * 1664525u + 1013904223u;
        double noise = ((seed >> 8) / 8388608.0 - 1.0);
        double tick = noise * exp(-in_beat * 60.0) * 0.3 + sin(2 * M_PI * 55.0 * in_beat * exp(-in_beat * 8.0) * 3.0) * exp(-in_beat * 14.0) * 0.4;
        double pan = (step & 1) ? 0.35 : 0.65;
        s.l[i] = q31(pluck * (1.0 - pan) * 2 + bass + tick);
        s.r[i] = q31(pluck * pan * 2 + bass + tick);
    }
    return s;
}

static Stereo silence(double seconds) { Stereo s; s.l.assign((size_t)(seconds * SR), 0); s.r = s.l; return s; }

// Hard: een blokgolf en ruis op bijna de volle schaal, met een stilte erin.
static Stereo harsh(double seconds) {
    size_t n = (size_t)(seconds * SR);
    Stereo s; s.l.resize(n); s.r.resize(n);
    unsigned seed = 99;
    for (size_t i = 0; i < n; ++i) {
        double t = i / SR;
        seed = seed * 1664525u + 1013904223u;
        double noise = ((seed >> 8) / 8388608.0 - 1.0);
        double sq = fmod(t * 110.0, 1.0) < 0.5 ? 0.98 : -0.98;
        double sine = sin(2 * M_PI * t * (60.0 + 6000.0 * t / seconds)) * 0.98;
        int part = (int)(t * 2.0) % 4;
        double v = part == 0 ? sq : part == 1 ? noise * 0.98 : part == 2 ? sine : 0.0;
        s.l[i] = q31(v);
        s.r[i] = q31(part == 1 ? -v : v);
    }
    return s;
}

static int failures;

// ---- een effect draaien zoals de base: blokken van 64 frames, een werkgeheugen dat leeg begint
struct Run {
    const Effect* fx;
    enum { GUARD = 256 };            // bewaakte woorden voor en achter het werkgeheugen: wie erbuiten schrijft, valt op
    std::vector<uint32_t> state;
    bool fresh = true;
    explicit Run(const Effect* e) : fx(e), state(e->bytes / 4 + 2 * GUARD, 0u) {
        for (int i = 0; i < GUARD; ++i) state[i] = state[state.size() - 1 - i] = 0xDEADBEEFu;
    }
    ~Run() {
        for (int i = 0; i < GUARD; ++i)
            if (state[i] != 0xDEADBEEFu || state[state.size() - 1 - i] != 0xDEADBEEFu) { printf("  FOUT: %s schreef buiten zijn werkgeheugen\n", fx->name); ++failures; break; }
    }
    void block(int32_t* l, int32_t* r, const int* values, unsigned period = PERIOD_120) {
        Op1fEffectBlock b = { 44, 0, 64, l, r, values, 1, fresh ? 1u : 0u, period, 0, state.data() + GUARD };
        fx->process(&b);
        fresh = false;
    }
    Stereo run(const Stereo& in, const int* values, unsigned period = PERIOD_120) {
        Stereo out = in;
        size_t blocks = in.l.size() / 64;
        out.l.resize(blocks * 64); out.r.resize(blocks * 64);
        for (size_t b = 0; b < blocks; ++b) block(&out.l[b * 64], &out.r[b * 64], values, period);
        return out;
    }
};

static double rms(const Buf& b, size_t from, size_t to) {
    double sum = 0;
    for (size_t i = from; i < to; ++i) { double v = b[i] / 2147483648.0; sum += v * v; }
    return to > from ? sqrt(sum / (to - from)) : 0.0;
}
static double db(double x) { return x > 1e-12 ? 20.0 * log10(x) : -240.0; }

static void fail(const char* fmt, ...) {
    va_list ap; va_start(ap, fmt);
    printf("  FOUT: "); vprintf(fmt, ap); printf("\n");
    va_end(ap);
    ++failures;
}

static void write_wav(const std::string& path, const Stereo& s) {
    FILE* f = fopen(path.c_str(), "wb");
    if (!f) { printf("kan %s niet schrijven\n", path.c_str()); return; }
    uint32_t n = (uint32_t)s.l.size(), bytes = n * 4;
    uint8_t h[44] = { 'R','I','F','F',0,0,0,0,'W','A','V','E','f','m','t',' ',16,0,0,0,1,0,2,0,0,0,0,0,0,0,0,0,4,0,16,0,'d','a','t','a',0,0,0,0 };
    uint32_t v = 36 + bytes; memcpy(h + 4, &v, 4);
    v = 44100; memcpy(h + 24, &v, 4);
    v = 44100 * 4; memcpy(h + 28, &v, 4);
    memcpy(h + 40, &bytes, 4);
    fwrite(h, 1, 44, f);
    for (uint32_t i = 0; i < n; ++i) { int16_t p[2] = { (int16_t)(s.l[i] >> 16), (int16_t)(s.r[i] >> 16) }; fwrite(p, 2, 2, f); }
    fclose(f);
}

int main(int argc, char** argv) {
    setvbuf(stdout, 0, _IONBF, 0);
    std::string render;
    for (int i = 1; i + 1 < argc; ++i) if (!strcmp(argv[i], "--render")) render = argv[i + 1];

    Stereo quiet = silence(8.0), hard = harsh(6.0), tune = music(16.0);

    for (int e = 0; e < 4; ++e) {
        const Effect& fx = EFFECTS[e];
        for (int type = 1; type <= fx.types; ++type) {
            char label[64];
            snprintf(label, sizeof label, "%s %c", fx.algo[(type - 1) >> 2], 'a' + ((type - 1) & 3));
            printf("graan %s / %s\n", fx.name, label);
            graan_set[0] = set_of((unsigned)(e * 3 + ((type - 1) >> 2)), (unsigned)((type - 1) & 3));

            // 1. stilte blijft stilte
            for (int a = 0; a <= 100; a += 50) for (int b = 0; b <= 100; b += 50) {
                int v[4] = { a, b, 50, 100 };
                Run run(&fx);
                Stereo out = run.run(quiet, v);
                double tail = fmax(rms(out.l, out.l.size() - 44100, out.l.size()), rms(out.r, out.r.size() - 44100, out.r.size()));
                if (db(tail) > -90.0) fail("stilte erin, %.1f dB eruit bij %d en %d", db(tail), a, b);
            }

            // 2. mix 0: het geluid zoals het kwam
            {
                int v[4] = { 70, 70, 50, 0 };
                Run run(&fx);
                Stereo out = run.run(tune, v);
                long worst = 0;
                for (size_t i = 0; i < out.l.size(); ++i) {
                    long d = labs((long)out.l[i] - (long)tune.l[i]); if (d > worst) worst = d;
                    d = labs((long)out.r[i] - (long)tune.r[i]); if (d > worst) worst = d;
                }
                if (worst > 32) fail("mix 0 verandert het geluid: tot %ld stappen", worst);
            }

            // 3. hard signaal, de knoppen in alle hoeken en bewegend, drie tempo's
            double loudest = -240.0;
            for (int corner = 0; corner < 6; ++corner) {
                static const int A[6] = { 0, 100, 0, 100, 50, 77 }, B[6] = { 0, 0, 100, 100, 50, 91 };
                Run run(&fx);
                Stereo out = hard;
                size_t blocks = hard.l.size() / 64;
                for (size_t k = 0; k < blocks; ++k) {
                    int v[4] = { A[corner], B[corner], corner * 20, 100 };
                    if (corner == 5) { v[0] = (int)(50 + 50 * sin(k * 0.05)); v[1] = (int)(50 + 50 * sin(k * 0.031)); }
                    unsigned period = corner == 4 ? PERIOD_120 * 3u : corner == 3 ? PERIOD_120 / 2u : PERIOD_120;          // 40, 240 en 120 tellen
                    run.block(&out.l[k * 64], &out.r[k * 64], v, period);
                }
                double level = fmax(rms(out.l, 0, blocks * 64), rms(out.r, 0, blocks * 64));
                if (db(level) > loudest) loudest = db(level);
                if (db(level) > db(rms(hard.l, 0, blocks * 64)) + 9.0) fail("hoek %d: het niveau is %.1f dB, erin %.1f dB", corner, db(level), db(rms(hard.l, 0, blocks * 64)));
            }

            // 4. muziek erin: het effect doet iets, en het niveau ligt in de buurt van wat erin ging
            {
                int v[4] = { 60, 60, e == 3 ? 60 : 50, 100 };
                Run run(&fx);
                Stereo out = run.run(tune, v);
                size_t n = out.l.size(), from = n / 4;
                double level = db(fmax(rms(out.l, from, n), rms(out.r, from, n))), in = db(rms(tune.l, from, n));
                printf("  hardste uitgang %.1f dB; muziek: %.1f dB (erin %.1f dB)\n", loudest, level, in);
                if (level < in - 30.0) fail("muziek erin, bijna niets eruit: %.1f dB", level);
                if (!render.empty()) {
                    char name[160];
                    snprintf(name, sizeof name, "%s/graan-%d-%s-%02d-%s-%c.wav", render.c_str(), e + 1, fx.name, type, fx.algo[(type - 1) >> 2], 'a' + ((type - 1) & 3));
                    write_wav(name, out);
                }
            }
        }
    }

    // ---- the filter and the space behind the engine, with every setting moving
    {
        printf("graan with filter and space\n");
        const Effect& fx = EFFECTS[0];
        Run run(&fx);
        Stereo out = hard;
        size_t blocks = hard.l.size() / 64;
        for (size_t k = 0; k < blocks; ++k) {
            unsigned step = (unsigned)(k / 60);
            graan_set[0] = (step % 11) | ((step & 3) << 4) | ((step % 5) << 6) | ((unsigned)(50 + 50 * sin(k * 0.02)) << 9) | ((unsigned)(50 + 50 * sin(k * 0.013)) << 16)
                         | ((step & 1) ? FILTER_ON : 0) | ((step & 2) ? SPACE_ON : 0) | (1u << 25);
            int v[4] = { (int)(50 + 50 * sin(k * 0.05)), (int)(50 + 50 * sin(k * 0.031)), (int)(50 + 50 * sin(k * 0.017)), 100 };
            run.block(&out.l[k * 64], &out.r[k * 64], v, k & 512 ? PERIOD_120 * 2u : PERIOD_120);
        }
        double level = fmax(rms(out.l, 0, blocks * 64), rms(out.r, 0, blocks * 64));
        printf("  loudest output %.1f dB (in %.1f dB)\n", db(level), db(rms(hard.l, 0, blocks * 64)));
        if (db(level) > db(rms(hard.l, 0, blocks * 64)) + 9.0) fail("too loud with filter and space: %.1f dB", db(level));

        graan_set[0] = set_of(3, 0, FILTER_ON | SPACE_ON);                          // silence in, silence out, with both on
        Run still(&fx);
        int v[4] = { 100, 100, 100, 100 };
        Stereo out2 = still.run(quiet, v);
        double tail = fmax(rms(out2.l, out2.l.size() - 44100, out2.l.size()), rms(out2.r, out2.r.size() - 44100, out2.r.size()));
        if (db(tail) > -90.0) fail("silence in, %.1f dB out with filter and space", db(tail));

        if (!render.empty()) {                                                    // to listen to: mist, a little darker, in a room
            graan_set[0] = (3u) | (2u << 6) | (70u << 9) | (55u << 16) | FILTER_ON | SPACE_ON | (1u << 25);
            Run room(&fx);
            int w[4] = { 60, 60, 50, 70 };
            write_wav(render + "/graan-5-mist-filter-space.wav", room.run(tune, w));
        }
    }

    // ---- the page, its keys and knobs, and what it keeps
    {
        printf("graan page\n");
        static Op1fEffect table;
        memset(&table, 0, sizeof table);
        table.count = 4;
        static const char* NAMES[4] = { "density", "contour", "linger", "mix" };
        for (int i = 0; i < 4; ++i) strcpy(table.params[i].name, NAMES[i]);
        asks[0].kind = OP1F_ASK_EFFECT; asks[0].bytes = sizeof(Op1fEffect); asks[0].what = &table;
        int canvas = 0;
        Op1fFrame frame = { 40, 0, 0, 0, 0, 0, 0, &op1f_card_graan, 0, &canvas };
        for (int i = 0; i < 18; ++i) graan_set[i] = 0;
        kept[kept_name(OP1F_KEEP_SYNTH, 2, "graan_set")] = std::to_string(set_of(9, 2));       // taps c
        kept[kept_name(OP1F_KEEP_DRUM, 1, "graan_set")] = "15";                                // not in order: the starting values
        not_now = 3;
        graan_shown(2, OP1F_SHOWN_UP);
        painted = 0;
        for (int i = 0; i < 4; ++i) graan_frame(&frame);
        const unsigned start = 3 | (2 << 6) | (60 << 9) | (40 << 16) | (1 << 25);
        if (graan_set[2] != set_of(9, 2)) fail("the kept settings of synth 3 were not read: %u", (unsigned)graan_set[2]);
        if (graan_set[9] != start) fail("settings that are not in order were taken: %u", (unsigned)graan_set[9]);
        if (graan_set[0] != start) fail("a sound without kept settings does not start at the starting values");
        if (painted < 60) fail("the page painted %d things, expected many more", painted);

        auto event = [](unsigned what, unsigned key, int turn, unsigned shift) {
            Op1fInput e = { 40, what, key, turn, 0, 0, shift, 1, 0, OP1F_KEY_THREAD };
            return graan_input(&e);
        };
        if (event(OP1F_TURN, 0, 1024, 0) != 0) fail("a plain turn was taken: it is the unit's");
        if (event(OP1F_TURN, 1, 1024, 1) != 0) fail("the ochre knob with shift was taken: nothing is behind it");
        event(OP1F_DOWN, 54, 0, 0); event(OP1F_UP, 54, 0, 0);                    // the next algorithm: bend
        event(OP1F_DOWN, 54, 0, 0);                                              // and round to weave
        event(OP1F_DOWN_SHIFT, 54, 0, 1);                                        // and back: bend
        event(OP1F_DOWN, 55, 0, 0);                                              // variation c to d
        event(OP1F_DOWN, 57, 0, 0);                                              // the space on
        event(OP1F_TURN, 0, 2 * 1024, 1);                                        // the time: an eighth to a half
        event(OP1F_TURN, 2, -5 * 1024, 1);                                       // the filter down by 10, and on
        graan_frame(&frame);
        unsigned want = 10u | (3u << 4) | (4u << 6) | (50u << 9) | (40u << 16) | FILTER_ON | SPACE_ON | (1u << 25);
        if (graan_set[2] != want) fail("after the clicks and turns the settings are %u, expected %u", (unsigned)graan_set[2], want);
        if (kept[kept_name(OP1F_KEEP_SYNTH, 2, "graan_set")] != std::to_string(want)) fail("the changed settings were not kept");
        kept[kept_name(OP1F_KEEP_SYNTH, 2, "graan_set")] = std::to_string(set_of(0, 1));          // another sound is loaded onto the slot
        graan_changed(OP1F_KEEP_SYNTH, 2, OP1F_KEPT_LOADED);
        graan_frame(&frame);
        if (graan_set[2] != set_of(0, 1)) fail("a loaded sound's settings were not read");
        graan_shown(2, 0);
        if (event(OP1F_DOWN, 54, 0, 0) != 0) fail("a click was taken while the page is not up");
    }

    if (!render.empty()) write_wav(render + "/graan-0-droog.wav", tune);
    printf(failures ? "\ngraan pc-test: %d FOUT(EN)\n" : "\ngraan pc-test: goed\n", failures);
    return failures ? 1 : 0;
}
