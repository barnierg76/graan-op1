// A stand-in for the base's header (open-field, module/build_r6e_card.h), for the second run of the PC test only.
//
// The real header holds the size of every struct for pointers of 32 bits, as on the unit; with it the test builds
// for 32 bits, and for those clang on Windows has no library of AddressSanitizer. This stand-in has the same names
// and the same fields in the same order without those sizes, so that the same sources build for 64 bits too, with
// AddressSanitizer and UBSan on: a read or a write outside the working memory, or arithmetic that overflows, stops
// the test and says where. It is never the source of a pack: build.py uses the real header.

#ifndef OP1F_BUILD_R6E_CARD_H
#define OP1F_BUILD_R6E_CARD_H

#define OP1F_NAMED(x)
#define OP1F_COLOUR(r, g, b) ((((unsigned)(r) & 0xf8u) << 8) | (((unsigned)(g) & 0xfcu) << 3) | (((unsigned)(b) & 0xffu) >> 3))

enum { OP1F_NO_FILE = -1, OP1F_TOO_LARGE = -2, OP1F_NOT_NOW = -3, OP1F_NO_FOLDER = -4, OP1F_BAD_NAME = -5, OP1F_FAILED = -6 };
enum { OP1F_DOWN = 1, OP1F_DOWN_SHIFT = 2, OP1F_UP = 3, OP1F_TURN = 4 };
enum { OP1F_KEY_THREAD = 1 };
enum { OP1F_SHOWN_UP = 1, OP1F_SHOWN_OFF = 2, OP1F_SHOWN_COVERED = 4 };
enum { OP1F_ASK_KEEPS = 6, OP1F_ASK_EFFECT = 7 };
enum { OP1F_KEEP_SYNTH = 1, OP1F_KEEP_DRUM = 2, OP1F_KEEP_TAPE = 4, OP1F_KEEP_MASTER = 8 };
enum { OP1F_KEPT_LOADED = 1, OP1F_KEPT_ENGINE = 2, OP1F_KEPT_SAVED = 3, OP1F_KEPT_START = 4, OP1F_KEPT_DROPPED = 5, OP1F_KEPT_MADE = 6 };
enum { OP1F_PLACE_DRUM = 8, OP1F_PLACE_MASTER = 16, OP1F_PLACE_HOSTED = 32 };
enum { OP1F_EFFECT_VALUES_MOST = 4 };

struct Op1fCard;
struct Op1fFolder;
struct Op1fFrame { unsigned bytes, frame, ms, mode, screen, shift, popup; const Op1fCard* page; unsigned disk; void* canvas; };
struct Op1fInput { unsigned bytes, what, key; int turn; unsigned mode, screen, shift, mine; const unsigned* record; unsigned thread; };
struct Op1fAsk { unsigned kind, bytes; const void* what; };
struct Op1fCard {
    unsigned mark, bytes, level, version;
    char name[16];
    void (*frame)(const Op1fFrame* now);
    const void* pictures;
    const char* (*pick)(const char* name);
    int (*input)(const Op1fInput* event);
    const Op1fFolder* folders;
    unsigned folder_count;
    const Op1fAsk* asks;
    unsigned ask_count;
};
struct Op1fKindHead { unsigned bytes; char name[16]; unsigned flags; void (*shown)(unsigned where, unsigned how); };
struct Op1fParam { char name[16]; int low, high, start; };
struct Op1fEffectBlock { unsigned bytes, place, frames; int* left; int* right; const int* values;
                         unsigned on, fresh, period, playing; void* state; };
struct Op1fEffect {
    Op1fKindHead head;
    char rides[16];
    unsigned cycles;
    unsigned state_bytes, state_align;
    void (*process)(const Op1fEffectBlock* now);
    void (*reset)(unsigned place, void* state);
    unsigned count;
    Op1fParam params[OP1F_EFFECT_VALUES_MOST];
};

extern "C" void op1f_log(int level, const char* file, int line, const char* format, ...);
extern "C" void op1f_paint_box(void* canvas, int x, int y, int w, int h, unsigned colour);
extern "C" void op1f_paint_mask(void* canvas, int x, int y, int w, int h, const unsigned char* cover, int stride, unsigned colour);
extern "C" int op1f_paint_text(void* canvas, int x, int y, const char* text, unsigned colour, int scale);
extern "C" int op1f_param_heard(const Op1fCard* card, unsigned ask, unsigned place, unsigned index, int* out);
extern "C" int op1f_value_get(const Op1fCard* card, unsigned where, unsigned which, const char* key, char* out, unsigned room);
extern "C" int op1f_value_set(const Op1fCard* card, unsigned where, unsigned which, const char* key, const char* text);

#endif
