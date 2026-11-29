// Graan for the OP-1 Field: the page (T3 on a sound, or T3 on the mixer for the master), the keys and knobs it
// takes, and the settings it keeps with each sound.
//
// Four columns, one above each knob: density, contour, linger, mix. Turning a knob is the unit's own work: those are
// the effect's values, so the LFOs can move them and the unit keeps them. What the page takes:
//   blue    click: the next algorithm (with shift: the one before)     shift and turn: the time
//   ochre   click: the next variation, a to d
//   grey    click: the filter on or off                                shift and turn: the filter
//   red     click: the space on or off                                 shift and turn: the space
// Those settings are the pack's own. They are kept with each synth and drum sound and with the master as one whole
// number, `graan_set` (level 7; graan.h says what its bits are), and stand in one word a place for the sound work.
//
// Threads: `input` comes on the firmware's key thread and only counts; `shown` and `changed` only note; the frame
// function, on the display thread, does everything else.

#include "graan.h"
#include "vp_page.h"

enum { FRAME_LEVEL_4 = 40, ASK = 0, MASTER = 16, FIRST_CLICK = 54, KNOBS = 4, TEXT = 16 };

volatile u32 graan_set[GRAAN_PLACES];

static const char ALGORITHM[GRAAN_ALGORITHMS][10] = { "weave", "steps", "stutter", "mist", "stairs", "pluck", "shuffle", "gate", "climb", "taps", "bend" };
static const char TIME[GRAAN_TIMES][5] = { "1/32", "1/16", "1/8", "1/4", "1/2" };
static const char KEY_SET[] = "graan_set";
static const char LOG_FILE[] = "op1f/graan.cpp";

// ---------------------------------------------------------------- what the other threads leave for the frame

static volatile u32 shown_where, shown_how;
static volatile u32 clicks[KNOBS], shift_clicks[KNOBS];
static volatile s32 turned[KNOBS];
static volatile u32 to_load;                              // a bit a place whose kept values are to be read

static struct {
    u32 started;
    u32 clicks[KNOBS], shift_clicks[KNOBS];
    s32 turned[KNOBS];
    u32 to_keep;                                          // a bit a place whose values are to be written
    u32 said;
} page;

extern "C" void graan_shown(unsigned where, unsigned how) OP1F_NAMED("graan_shown");
extern "C" void graan_shown(unsigned where, unsigned how) {
    shown_where = where;
    shown_how = how;
}

extern "C" void graan_changed(unsigned where, unsigned which, unsigned how) OP1F_NAMED("graan_changed");
extern "C" void graan_changed(unsigned where, unsigned which, unsigned how) {
    if (how == (unsigned)OP1F_KEPT_SAVED) return;
    u32 place = where == (unsigned)OP1F_KEEP_SYNTH ? which : where == (unsigned)OP1F_KEEP_DRUM ? 8u + which : where == (unsigned)OP1F_KEEP_MASTER ? (u32)MASTER : 99u;
    if (place <= (u32)MASTER) to_load |= 1u << place;
}

extern "C" int graan_input(const Op1fInput* event) OP1F_NAMED("graan_input");
extern "C" int graan_input(const Op1fInput* event) {
    if (!event->mine || !(shown_how & (u32)OP1F_SHOWN_UP)) return 0;
    if (event->what == (unsigned)OP1F_TURN) {
        if (!event->shift || event->key >= (unsigned)KNOBS || event->key == 1u) return 0;   // a plain turn is the unit's; the ochre knob has nothing behind shift
        turned[event->key] += event->turn;
        return 1;
    }
    if (event->key < (unsigned)FIRST_CLICK || event->key >= (unsigned)(FIRST_CLICK + KNOBS)) return 0;
    u32 knob = event->key - (unsigned)FIRST_CLICK;
    if (event->what == (unsigned)OP1F_DOWN) ++clicks[knob];
    else if (event->what == (unsigned)OP1F_DOWN_SHIFT) ++shift_clicks[knob];
    return 1;
}

// ---------------------------------------------------------------- the settings: kept, read, changed

static inline unsigned where_of(u32 place) { return place == (u32)MASTER ? (unsigned)OP1F_KEEP_MASTER : place >= 8u ? (unsigned)OP1F_KEEP_DRUM : (unsigned)OP1F_KEEP_SYNTH; }
static inline unsigned which_of(u32 place) { return place == (u32)MASTER ? 0u : place & 7u; }

static u32 in_order(u32 set) {
    return (set & (u32)GRAAN_SET) && (set >> 26) == 0 && (set & 15u) < (u32)GRAAN_ALGORITHMS && ((set >> 6) & 7u) < (u32)GRAAN_TIMES
        && ((set >> 9) & 127u) <= 100u && ((set >> 16) & 127u) <= 100u;
}

// A place's kept settings read into its word. Answers 0 when the base says not now: asked again at the next frame.
static u32 load(u32 place) {
    char text[TEXT];
    u32 set = (u32)GRAAN_SET_START, got = 0;
    int answer = op1f_value_get(&op1f_card_graan, where_of(place), which_of(place), KEY_SET, text, sizeof text);
    if (answer == OP1F_NOT_NOW) return 0;
    if (answer > 0 && vp_digits(text, &got) && in_order(got)) set = got;
    graan_set[place] = set;
    return 1;
}

static u32 keep(u32 place) {
    char text[TEXT];
    vp_number(text, graan_set[place]);
    int answer = op1f_value_set(&op1f_card_graan, where_of(place), which_of(place), KEY_SET, text);
    if (answer == OP1F_NOT_NOW) return 0;
    if (answer != 0 && page.said < 4u) { ++page.said; op1f_log(2, LOG_FILE, 1, "graan: the settings of place %u were not kept: the base answered %d", place, answer); }
    return 1;
}

static inline s32 steps_of(u32 knob) {
    s32 steps = (turned[knob] - page.turned[knob]) >> 10;                                   // 1024 a step of the knob
    page.turned[knob] += steps << 10;
    return steps;
}
static inline u32 field(u32 set, u32 at, u32 mask, s32 by, s32 most) {
    s32 v = vp_clamp((s32)((set >> at) & mask) + by, 0, most);
    return (set & ~(mask << at)) | ((u32)v << at);
}

// What the owner did on the page since the last frame, done to the place whose page is up.
static void take_input(u32 place) {
    u32 before = graan_set[place], set = before ? before : (u32)GRAAN_SET_START;
    u32 news[KNOBS], shifted[KNOBS];
    for (u32 k = 0; k < (u32)KNOBS; ++k) {
        u32 c = clicks[k], sc = shift_clicks[k];
        news[k] = (c - page.clicks[k]) & 63u;
        shifted[k] = (sc - page.shift_clicks[k]) & 63u;
        page.clicks[k] = c;
        page.shift_clicks[k] = sc;
    }
    u32 algorithm = set & 15u;
    for (u32 n = news[0]; n; --n) algorithm = algorithm + 1u >= (u32)GRAAN_ALGORITHMS ? 0u : algorithm + 1u;
    for (u32 n = shifted[0]; n; --n) algorithm = algorithm == 0u ? (u32)GRAAN_ALGORITHMS - 1u : algorithm - 1u;
    set = (set & ~15u) | algorithm;
    set = (set & ~(3u << 4)) | ((((set >> 4) + news[1] + shifted[1]) & 3u) << 4);
    if ((news[2] + shifted[2]) & 1u) set ^= (u32)GRAAN_FILTER_ON;
    if ((news[3] + shifted[3]) & 1u) set ^= (u32)GRAAN_SPACE_ON;
    set = field(set, 6, 7u, steps_of(0), GRAAN_TIMES - 1);
    s32 by = steps_of(2);
    if (by) set = field(set, 9, 127u, 2 * by, 100) | (u32)GRAAN_FILTER_ON;                   // turning it is asking for it
    by = steps_of(3);
    if (by) set = field(set, 16, 127u, 2 * by, 100) | (u32)GRAAN_SPACE_ON;
    if (set != before) {
        graan_set[place] = set;
        page.to_keep |= 1u << place;
    }
}

// Clicks and turns made while no page of ours could take them are forgotten.
static void forget_input() {
    for (u32 k = 0; k < (u32)KNOBS; ++k) {
        page.clicks[k] = clicks[k];
        page.shift_clicks[k] = shift_clicks[k];
        page.turned[k] = turned[k];
    }
}

// ---------------------------------------------------------------- the picture

static void paint(void* canvas, u32 where, u32 how) {
    char text[TEXT];
    u32 set = graan_set[graan_place(where)];
    if (set == 0) set = (u32)GRAAN_SET_START;
    const Op1fEffect* effect = (const Op1fEffect*)op1f_card_graan.asks[ASK].what;

    op1f_paint_box(canvas, 0, 0, VP_SCREEN_W, VP_SCREEN_H, VP_PAPER);
    op1f_paint_text(canvas, 13, 9, "graan", VP_PINK, 2);
    op1f_paint_text(canvas, 15, 10, "graan", VP_AQUA, 2);
    op1f_paint_text(canvas, 14, 9, "graan", VP_WHITE, 2);
    if (how & (u32)OP1F_SHOWN_OFF) op1f_paint_text(canvas, 84, 9, "off", VP_ORANGE, 2);

    for (u32 k = 0; k < (u32)KNOBS; ++k) {                                 // the four values, as the sound plays them
        int cx = VP_COLUMN_FIRST + (int)k * VP_COLUMN_PITCH;
        int value = 0;
        int heard = op1f_param_heard(&op1f_card_graan, ASK, where, k, &value) == 0;
        vp_ring(canvas, cx, 70, heard ? vp_part(value, 20) : 0, VP_INK[k], 1);
        if (heard) vp_number(text, (u32)vp_clamp(value, 0, 100)); else { text[0] = '-'; text[1] = 0; }
        vp_text(canvas, cx, 63, text, VP_WHITE, 2);
        vp_text(canvas, cx, 108, effect->params[k].name, VP_DIM, 1);
        op1f_paint_box(canvas, cx - 20, 176, 40, 4, VP_KNOB[k]);
    }

    // under each knob, what its click and its turn with shift do
    int cx = VP_COLUMN_FIRST;
    vp_text_misreg(canvas, cx, 126, ALGORITHM[vp_min((s32)(set & 15u), GRAAN_ALGORITHMS - 1)], VP_WHITE, 2);
    vp_text(canvas, cx, 150, TIME[vp_min((s32)((set >> 6) & 7u), GRAAN_TIMES - 1)], VP_DIM, 2);
    cx += VP_COLUMN_PITCH;
    text[0] = 'v'; text[1] = 'a'; text[2] = 'r'; text[3] = ' '; text[4] = (char)('a' + ((set >> 4) & 3u)); text[5] = 0;
    vp_text_misreg(canvas, cx, 126, text, VP_WHITE, 2);
    cx += VP_COLUMN_PITCH;
    u32 on = set & (u32)GRAAN_FILTER_ON;
    if (on) vp_text_misreg(canvas, cx, 126, "filter", VP_WHITE, 2); else vp_text(canvas, cx, 126, "filter", VP_FAINT, 2);
    vp_dots(canvas, cx, 154, vp_part((int)((set >> 9) & 127u), 10), on ? VP_INK[2] : (unsigned)VP_FAINT);
    cx += VP_COLUMN_PITCH;
    on = set & (u32)GRAAN_SPACE_ON;
    if (on) vp_text_misreg(canvas, cx, 126, "space", VP_WHITE, 2); else vp_text(canvas, cx, 126, "space", VP_FAINT, 2);
    vp_dots(canvas, cx, 154, vp_part((int)((set >> 16) & 127u), 10), on ? VP_INK[3] : (unsigned)VP_FAINT);

    vp_text(canvas, VP_SCREEN_W / 2, 206, "click: algo  var  filter  space     shift+turn: time  -  filter  space", VP_FAINT, 1);
}

extern "C" void graan_frame(const Op1fFrame* now) OP1F_NAMED("graan_frame");
extern "C" void graan_frame(const Op1fFrame* now) {
    if (now->bytes < (u32)FRAME_LEVEL_4) return;
    if (!page.started) {                                  // the first frame: every place's kept settings are read
        page.started = 1;
        to_load |= (1u << (MASTER + 1)) - 1u;
        graan_set[GRAAN_PLACES - 1] = (u32)GRAAN_SET_START;
    }
    for (u32 place = 0; place <= (u32)MASTER && to_load != 0u; ++place) {
        u32 bit = 1u << place;
        if ((to_load & bit) && load(place)) { to_load &= ~bit; page.to_keep &= ~bit; }
    }
    u32 how = shown_how, where = shown_where;
    u32 up = (how & (u32)OP1F_SHOWN_UP) && now->page == &op1f_card_graan;
    if (up && where <= (u32)MASTER && !(to_load & (1u << where))) take_input(where);
    else forget_input();
    for (u32 place = 0; place <= (u32)MASTER && page.to_keep != 0u; ++place) {
        u32 bit = 1u << place;
        if ((page.to_keep & bit) && keep(place)) page.to_keep &= ~bit;
    }
    if (up && now->canvas != 0) paint(now->canvas, where, how);
}
