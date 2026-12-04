/* =============================================================================
 * game/lab_sdffont.c: the SDF FONT lab: the real font beside the vector font
 *
 * What it shows: render/sdffont.h, Inter baked into a distance-field atlas.
 * Three columns of the same word at cap heights from 12 to 96 units: Inter
 * Regular, Inter SemiBold, and the vector font's display face for
 * comparison (same call, same place, same meaning of 'size'). Under them a
 * line of kerned pairs and Latin-1 letters, then one number that changes
 * every tick, drawn three times: with SDFFONT_TABULAR (its digits keep
 * their columns and the line under it its length), without (it jitters),
 * and in the vector font. The atlas itself is shown at the right. FIRE
 * holds the number still.
 *
 * The state is the number alone; the font's textures are drawing state and
 * live in the .c file (game/labs_gpu.h says why).
 *
 * start / update: the number. draw: text, through render/sdffont.h and,
 * for comparison, render/font.h. bot: taps FIRE.
 *
 * THE FONT'S TEXTURES. An SdfFont owns two GPU textures, so it is drawing
 * state: a file-scope 'static' here, made the first time a frame with a
 * GPU is drawn and released through lab_gpu_on_release (game/labs_gpu.h)
 * before the device goes. With a collecting renderer (the tests: no GPU) a
 * font of test textures stands in, so the same drawing code runs and its
 * vertices are counted.
 * ============================================================================= */

#include <stdbool.h>
#include <SDL3/SDL_stdinc.h>
#include "input/input.h"
#include "render/renderer.h"
#include "game/lab_tick.h"
#include "game/lab.h"

#include <stdio.h>   /* snprintf */
#include <SDL3/SDL.h>
#include "core/config.h"
#include "render/font.h"
#include "render/sdffont.h"
#include "game/labs_gpu.h"

typedef struct LabSdffont {
    Uint32 count;     /* the number shown, in hundredths: it grows every tick */
    int    held;      /* 1 while FIRE has stopped the count (an int: the tests compare bytes) */
    int    presses;   /* how many times FIRE held or let go */
} LabSdffont;

/* Starts the lab: the number at its first value, counting. */
static void lab_sdffont_start(LabSdffont *s, Uint64 seed);

/* One tick: the number grows unless held; FIRE holds it or lets it go. */
static void lab_sdffont_update(LabSdffont *s, const LabTick *t);

/* The three columns of sizes, the sample line, the three numbers and the atlas. */
static void lab_sdffont_draw(const LabSdffont *s, Renderer *r, float alpha, float time);

/* Taps FIRE now and then, so the number is seen both running and still. */
static void lab_sdffont_bot(const LabSdffont *s, Input *in, Uint64 tick);

/* The lab's numbers: screen units. */
static const float REGULAR_X    = 60.0f;     /* the three columns' left edges */
static const float SEMIBOLD_X   = 620.0f;
static const float VECTOR_X     = 1220.0f;
static const float HEAD_Y       = 118.0f;    /* the columns' titles */
static const float ROWS_TOP     = 160.0f;    /* the first row's capitals' top */
static const float ROW_GAP      = 26.0f;     /* one row's top to the next: this much ... */
static const float ROW_SHARE    = 1.0f;      /* ... plus this share of the row's size */
static const float LABEL_SIZE   = 16.0f;
static const float SAMPLE_Y     = 686.0f;    /* the sample lines */
static const float SAMPLE_SIZE  = 22.0f;
static const float SAMPLE_STEP  = 46.0f;
static const float NUMBER_X     = 60.0f;     /* the tabular number's column */
static const float PLAIN_X      = 620.0f;    /* the same number without the flag */
static const float NUMBER_Y     = 800.0f;    /* the numbers' labels */
static const float NUMBER_STEP  = 34.0f;     /* a label to its number */
static const float NUMBER_SIZE  = 44.0f;
static const float VECTOR_SIZE  = 30.0f;     /* the vector font's number: its glyphs are wider */
static const float RULE_DROP    = 20.0f;     /* the measuring line, this far under a number's baseline */
static const float RULE_WIDTH   = 3.0f;
static const float ATLAS_X      = 1790.0f;   /* the atlas picture's middle */
static const float ATLAS_Y      = 850.0f;
static const float ATLAS_SCALE  = 0.35f;     /* screen units a texel */
static const float HELP_Y       = 985.0f;    /* above the labs' own DEMO line at the bottom */
static const float HELP_SIZE    = 18.0f;

/* The rows' cap heights, small to large. */
static const float SIZES[] = { 12.0f, 16.0f, 24.0f, 36.0f, 48.0f, 72.0f, 96.0f };
enum { SIZE_COUNT = sizeof SIZES / sizeof SIZES[0] };   /* bytes of the table / bytes of one float */

enum {
    COUNT_START = 1000000,   /* 10000.00: the number's first value, in hundredths */
    COUNT_STEP  = 137,       /* added each tick: every digit of the last five turns over */
    COUNT_WRAP  = 9000000,   /* back to the start here, so the number keeps its length */
};

/* Colours: art direction, so they stay in code. */
static const Color TEXT   = { 0.9f, 0.94f, 1.0f, 1.0f };
static const Color DIM    = { 0.55f, 0.7f, 0.85f, 1.0f };
static const Color VECTOR = { 0.3f, 0.9f, 1.0f, 1.0f };
static const Color RULE   = { 1.0f, 0.85f, 0.3f, 1.0f };
static const Color ATLAS  = { 0.7f, 0.7f, 0.7f, 1.0f };

/* The sample line: pairs the font kerns, then Latin-1 letters and signs,
 * written as UTF-8 bytes so this file stays plain ASCII ("\xC3\xA9" is an
 * e with an acute accent; the "" after an escape ends it before a letter
 * that could be read as one more hex digit). */
static const char *const SAMPLE =
    "AV To Wa Ty. fa\xC3\xA7" "ade, na\xC3\xAFve, \xC3\x86r\xC3\xB8, Stra\xC3\x9F" "e, 25 \xC2\xB0" "C \xC2\xB1 3, \xC2\xA3" "40, \xC2\xBD";

/* The drawing state: the font on the GPU (zeroed = not made), the device
 * it was made on (BORROWED: the renderer's), and a stand-in for the tests. */
static SdfFont        g_font;
static SDL_GPUDevice *g_gpu;
static bool           g_tried;
static SdfFont        g_test_font;

/* lab_gpu_on_release: the textures go before the device does. */
static void release_font(void)
{
    sdffont_gpu_shutdown(&g_font, g_gpu);
    g_gpu = NULL;
    g_tried = false;   /* a new device makes them again */
}

/* The font to draw with through 'r'. Never NULL: if the GPU refused, the
 * font is zeroed and sdffont_draw_text draws nothing. */
static const SdfFont *lab_font(Renderer *r)
{
    if (renderer_is_collecting(r)) {
        sdffont_test_init(&g_test_font);
        return &g_test_font;
    }
    if (!g_tried) {
        g_tried = true;   /* once, whether it works or not: no retry every frame */
        g_gpu = renderer_gpu(r);
        if (sdffont_gpu_init(&g_font, g_gpu)) {
            (void)lab_gpu_on_release(release_font);
        }
    }
    return &g_font;
}

static void lab_sdffont_start(LabSdffont *s, Uint64 seed)
{
    (void)seed;   /* no randomness here */
    s->count = COUNT_START;
}

static void lab_sdffont_update(LabSdffont *s, const LabTick *t)
{
    if (input_pressed(t->in, ACTION_FIRE)) {
        s->held = !s->held;
        s->presses++;
        lab_emit(t, EVT_LAB_PING, s->held, NUMBER_X);
    }
    if (!s->held) {
        s->count += COUNT_STEP;
        if (s->count >= COUNT_WRAP) {
            s->count = COUNT_START;
        }
    }
}

/* The same word at every size, in three columns: the two faces of the real
 * font and the vector font, each with the capitals' top at the row's y. */
static void draw_sizes(Renderer *r, const SdfFont *f)
{
    sdffont_draw_text(r, f, SDFFONT_SEMIBOLD, "Inter Regular", vec2(REGULAR_X, HEAD_Y), LABEL_SIZE, FONT_ALIGN_LEFT, 0, DIM);
    sdffont_draw_text(r, f, SDFFONT_SEMIBOLD, "Inter SemiBold", vec2(SEMIBOLD_X, HEAD_Y), LABEL_SIZE, FONT_ALIGN_LEFT, 0, DIM);
    sdffont_draw_text(r, f, SDFFONT_SEMIBOLD, "The vector font", vec2(VECTOR_X, HEAD_Y), LABEL_SIZE, FONT_ALIGN_LEFT, 0, DIM);
    float y = ROWS_TOP;
    for (int i = 0; i < SIZE_COUNT; i++) {
        const float size = SIZES[i];
        char word[32], plain[32];   /* snprintf never writes past 'sizeof' bytes */
        snprintf(word, sizeof word, "Caf\xC3\xA9 %d", (int)size);
        snprintf(plain, sizeof plain, "Cafe %d", (int)size);   /* the vector font is ASCII only */
        sdffont_draw_text(r, f, SDFFONT_REGULAR, word, vec2(REGULAR_X, y), size, FONT_ALIGN_LEFT, 0, TEXT);
        sdffont_draw_text(r, f, SDFFONT_SEMIBOLD, word, vec2(SEMIBOLD_X, y), size, FONT_ALIGN_LEFT, 0, TEXT);
        font_draw_text(r, plain, vec2(VECTOR_X, y), size, FONT_ALIGN_LEFT, VECTOR);
        y += size * ROW_SHARE + ROW_GAP;
    }
    sdffont_draw_text(r, f, SDFFONT_REGULAR, SAMPLE, vec2(REGULAR_X, SAMPLE_Y), SAMPLE_SIZE, FONT_ALIGN_LEFT, 0, TEXT);
    sdffont_draw_text(r, f, SDFFONT_SEMIBOLD, SAMPLE, vec2(REGULAR_X, SAMPLE_Y + SAMPLE_STEP), SAMPLE_SIZE, FONT_ALIGN_LEFT, 0, TEXT);
}

/* A line under a number, as long as the number measures: it shows at a
 * glance whether the width holds still. */
static void draw_rule(Renderer *r, float x, float width)
{
    const float y = NUMBER_Y + NUMBER_STEP + NUMBER_SIZE + RULE_DROP;
    renderer_line(r, vec2(x, y), vec2(x + width, y), RULE_WIDTH, RULE);
}

/* The number three ways: tabular, plain, and in the vector font. */
static void draw_numbers(const LabSdffont *s, Renderer *r, const SdfFont *f)
{
    char number[32];
    snprintf(number, sizeof number, "%u.%02u km", (unsigned)(s->count / 100), (unsigned)(s->count % 100));
    sdffont_draw_text(r, f, SDFFONT_SEMIBOLD, "Tabular", vec2(NUMBER_X, NUMBER_Y), LABEL_SIZE, FONT_ALIGN_LEFT, 0, DIM);
    sdffont_draw_text(r, f, SDFFONT_REGULAR, number, vec2(NUMBER_X, NUMBER_Y + NUMBER_STEP), NUMBER_SIZE,
                      FONT_ALIGN_LEFT, SDFFONT_TABULAR, TEXT);
    draw_rule(r, NUMBER_X, sdffont_text_width(SDFFONT_REGULAR, number, NUMBER_SIZE, SDFFONT_TABULAR));

    sdffont_draw_text(r, f, SDFFONT_SEMIBOLD, "Proportional", vec2(PLAIN_X, NUMBER_Y), LABEL_SIZE, FONT_ALIGN_LEFT, 0, DIM);
    sdffont_draw_text(r, f, SDFFONT_REGULAR, number, vec2(PLAIN_X, NUMBER_Y + NUMBER_STEP), NUMBER_SIZE, FONT_ALIGN_LEFT, 0, TEXT);
    draw_rule(r, PLAIN_X, sdffont_text_width(SDFFONT_REGULAR, number, NUMBER_SIZE, 0));

    char upper[32];   /* the vector font's own look is capitals */
    snprintf(upper, sizeof upper, "%u.%02u KM", (unsigned)(s->count / 100), (unsigned)(s->count % 100));
    sdffont_draw_text(r, f, SDFFONT_SEMIBOLD, "The vector font", vec2(VECTOR_X, NUMBER_Y), LABEL_SIZE, FONT_ALIGN_LEFT, 0, DIM);
    font_draw_text(r, upper, vec2(VECTOR_X, NUMBER_Y + NUMBER_STEP), VECTOR_SIZE, FONT_ALIGN_LEFT, VECTOR);
}

/* The regular face's atlas as it is: every glyph's distance field. */
static void draw_atlas(Renderer *r, const SdfFont *f)
{
    const Texture *atlas = &f->atlas[SDFFONT_REGULAR];
    const float w = (float)atlas->width * ATLAS_SCALE, h = (float)atlas->height * ATLAS_SCALE;
    sdffont_draw_text(r, f, SDFFONT_SEMIBOLD, "The atlas", vec2(ATLAS_X, ATLAS_Y - h * 0.5f - LABEL_SIZE * 2.0f), LABEL_SIZE,
                      FONT_ALIGN_CENTER, 0, DIM);
    renderer_sprite(r, atlas, vec2(ATLAS_X, ATLAS_Y), w, h, 0.0f, ATLAS);
}

static void lab_sdffont_draw(const LabSdffont *s, Renderer *r, float alpha, float time)
{
    (void)alpha;   /* nothing moves between ticks: the number is whole each tick */
    (void)time;
    const SdfFont *f = lab_font(r);
    draw_sizes(r, f);
    draw_numbers(s, r, f);
    draw_atlas(r, f);
    font_draw_text(r, s->held ? "FIRE: LET THE NUMBER RUN" : "FIRE: HOLD THE NUMBER STILL",
                   vec2((float)GAME_WIDTH * 0.5f, HELP_Y), HELP_SIZE, FONT_ALIGN_CENTER, DIM);
}

static void lab_sdffont_bot(const LabSdffont *s, Input *in, Uint64 tick)
{
    (void)s;
    in->down[ACTION_FIRE] = (tick % 180) < 3;   /* a short tap every three seconds */
}

/* ---- Registration: this file is the whole lab ---------------------------------- */
LAB_DEFINE(sdffont, LabSdffont, "SDF FONT", "A REAL FONT FROM A DISTANCE FIELD ATLAS: TWO WEIGHTS - SIZES - TABULAR DIGITS", "ui", NULL);
