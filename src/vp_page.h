// vp_page.h: what the pages of the BARNIR packs share: the palette, the drawing, and the small text work.
//
// The look is BARNIR's (riso print on dark paper: rings of dots, a second ink a pixel out of register, colours that
// glow) laid out the OP-1's way: four columns, one above each knob, each ending in a bar of its knob's colour.
// Everything here runs on the display thread, from a pack's frame function, and paints with the base's helpers.

#ifndef VP_PAGE_H
#define VP_PAGE_H

#include "vp.h"

// BARNIR's inks (the plug-ins' ui/Style.h).
enum {
    VP_PAPER = OP1F_COLOUR(0x17, 0x10, 0x12),          // dark paper
    VP_TRACK = OP1F_COLOUR(0x48, 0x38, 0x3c),
    VP_FAINT = OP1F_COLOUR(0x8c, 0x7b, 0x7d),
    VP_DIM = OP1F_COLOUR(0xcf, 0xc0, 0xbf),
    VP_WHITE = OP1F_COLOUR(0xf1, 0xe9, 0xda),          // paper white
    VP_PINK = OP1F_COLOUR(0xf2, 0x7a, 0x6a),           // coral
    VP_AQUA = OP1F_COLOUR(0x5f, 0xcf, 0xc4),
    VP_AMBER = OP1F_COLOUR(0xf2, 0xb8, 0x4b),
    VP_VIOLET = OP1F_COLOUR(0xb9, 0xa4, 0xee),
    VP_ORANGE = OP1F_COLOUR(0xe9, 0x69, 0x4f),
};
static const unsigned VP_INK[4] = { VP_PINK, VP_AQUA, VP_AMBER, VP_VIOLET };
// The OP-1 Field's four knobs: blue, ochre, grey, red.
static const unsigned VP_KNOB[4] = { OP1F_COLOUR(0x3c, 0x60, 0x87), OP1F_COLOUR(0x8a, 0x65, 0x3c), OP1F_COLOUR(0xa2, 0xa4, 0xa6), OP1F_COLOUR(0xe5, 0x28, 0x17) };

enum { VP_SCREEN_W = 480, VP_SCREEN_H = 224, VP_COLUMN_FIRST = 60, VP_COLUMN_PITCH = 120 };

static inline int vp_text_width(const char* text, int scale) {
    int n = 0;
    while (text[n]) ++n;
    return n ? (6 * n - 1) * scale : 0;
}
static inline void vp_text(void* canvas, int middle, int y, const char* text, unsigned colour, int scale) {
    op1f_paint_text(canvas, middle - (vp_text_width(text, scale) >> 1), y, text, colour, scale);
}
// A text with its two other inks a pixel out of register under it.
static inline void vp_text_misreg(void* canvas, int middle, int y, const char* text, unsigned colour, int scale) {
    int x = middle - (vp_text_width(text, scale) >> 1);
    op1f_paint_text(canvas, x - 1, y, text, VP_PINK, scale);
    op1f_paint_text(canvas, x + 1, y + 1, text, VP_AQUA, scale);
    op1f_paint_text(canvas, x, y, text, colour, scale);
}

// A ring of twenty dots round (cx, cy): the first `lit` in `ink`, glowing when `glow`, the rest in the track's colour.
static void __attribute__((noinline, unused)) vp_ring(void* canvas, int cx, int cy, int lit, unsigned ink, int glow) {
    for (int i = 0; i < 20; ++i) {
        int x = cx + VP_RING[2 * i], y = cy + VP_RING[2 * i + 1];
        if (i >= lit) op1f_paint_box(canvas, x - 1, y - 1, 2, 2, VP_TRACK);
        else if (glow) op1f_paint_mask(canvas, x - 3, y - 3, 7, 7, VP_GLOW, 7, ink);
        else op1f_paint_box(canvas, x - 1, y - 1, 3, 3, ink);
    }
}

// A row of ten small dots, `lit` of them in `ink`, centred on `middle`.
static void __attribute__((noinline, unused)) vp_dots(void* canvas, int middle, int y, int lit, unsigned ink) {
    for (int i = 0; i < 10; ++i) op1f_paint_box(canvas, middle - 39 + i * 8, y, 6, 3, i < lit ? ink : VP_TRACK);
}

// A value of 0 to 100 as so many of `of` dots, with no division.
static inline int vp_part(int value, int of) { return (vp_clamp(value, 0, 100) * of * 656 + 32768) >> 16; }

// A whole number as decimal text, with no division; answers its length.
static unsigned __attribute__((noinline, unused)) vp_number(char* out, u32 n) {
    static const u32 TEN[10] = { 1000000000u, 100000000u, 10000000u, 1000000u, 100000u, 10000u, 1000u, 100u, 10u, 1u };
    unsigned at = 0;
    for (int i = 0; i < 10; ++i) {
        unsigned digit = 0;
        while (n >= TEN[i]) { n -= TEN[i]; ++digit; }
        if (digit || at || i == 9) out[at++] = (char)('0' + digit);
    }
    out[at] = 0;
    return at;
}
// The other way: the digits at the start of a text. Answers 0 when it does not start with a digit.
static unsigned __attribute__((noinline, unused)) vp_digits(const char* text, u32* out) {
    u32 n = 0;
    unsigned at = 0;
    while (text[at] >= '0' && text[at] <= '9' && at < 10u) { n = n * 10u + (u32)(text[at] - '0'); ++at; }
    *out = n;
    return at;
}

#endif
