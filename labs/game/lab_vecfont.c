/* =============================================================================
 * game/lab_vecfont.c: the VECFONT lab, the vector font's every character
 *
 * What it shows: render/vecfont.h and render/font.h, on two pages that FIRE
 * switches between.
 *
 * THE FACES. Three columns, one for each face: DISPLAY (font_draw_text, the
 * engine's look, every glyph one width), READING (finer, proportional,
 * corners cut) and ROUND (proportional, true curves). Each column has a
 * chart of every printable ASCII character ('!' to '~') with each row's
 * baseline drawn so the descenders show, and below it the same paragraph of
 * mixed case and punctuation wrapped by vecfont_wrap into a box: the pointer
 * (in a box) or MOVE_X (A / D) sets the boxes' width, and the size slider
 * (drag it, the wheel, the up and down arrows or W / S) the letters' size.
 * The lines each face needs are counted.
 *
 * STYLED TEXT. One line in each face, once for each look a FontStyle
 * (render/font.h) gives: plain, bold, light, italic, a gradient, a shadow,
 * wide spacing, flat and glowing, and all of them at once. The size slider
 * works here too.
 *
 * The state's rules are lab_hello.c's: fixed size, no pointer it owns.
 * Every field is 4 bytes wide, so the struct has no padding and two runs
 * compare byte for byte.
 *
 * The rules (start / update) keep three numbers: the paragraphs' width,
 * their size and the page, and count the lines each face needs with
 * vecfont_wrap (pure: render/vecfont.h needs no renderer). The drawing wraps
 * the paragraph again at the blended width and size into a local array of
 * spans and draws each line with font_draw_face_span; the chart draws each
 * character alone with font_draw_face_text, centred in its cell; the styled
 * page fills a FontStyle for each row and draws it with font_draw_styled.
 * ============================================================================= */

#include <stdbool.h>
#include <SDL3/SDL_stdinc.h>
#include "input/input.h"
#include "render/renderer.h"
#include "game/lab_tick.h"
#include "game/lab.h"

#include <stdio.h>   /* snprintf */
#include <SDL3/SDL.h>
#include "core/config.h"   /* GAME_WIDTH */
#include "core/math.h"
#include "render/font.h"
#include "render/neon.h"
#include "render/vecfont.h"

/* The most lines of a paragraph drawn (the rest are counted). */
enum { VECFONT_LAB_MAX_LINES = 64 };

typedef struct LabVecfont {
    float width, prev_width;           /* the paragraphs' wrapping width, screen units (prev_: last tick's) */
    float size, prev_size;             /* the paragraphs' cap height, screen units */
    int   page;                        /* 0: the faces, 1: styled text */
    int   switches;                    /* how many times FIRE turned the page */
    int   lines[VECFONT_FACE_COUNT];   /* the lines each face's paragraph needs at this width and size (vecfont_wrap) */
} LabVecfont;

/* Starts the lab: the faces' page, boxes as wide as their columns, a middle size. */
static void lab_vecfont_start(LabVecfont *s, Uint64 seed);

/* One tick: the pointer or MOVE_X sets the width, the slider and the arrows
 * the size, FIRE the page; counts the lines each paragraph then needs. */
static void lab_vecfont_update(LabVecfont *s, const LabTick *t);

/* The page: the three faces' charts and wrapped paragraphs, or the styled lines; and the size slider. */
static void lab_vecfont_draw(const LabVecfont *s, Renderer *r, float alpha, float time);

/* Sweeps the width one way and the other, nudges the size, and turns the page now and then. */
static void lab_vecfont_bot(const LabVecfont *s, Input *in, Uint64 tick);

/* The lab's numbers, in screen units (1920 x 1080) and seconds. */
static const float COLUMN_X      = 40.0f;    /* the first face's column: its left edge */
static const float COLUMN_STEP   = 620.0f;   /* one column to the next */
static const float CHART_LABEL_Y = 118.0f;   /* the columns' titles */
static const float CHART_TOP     = 152.0f;   /* the first row of glyphs */
static const float CELL_W        = 25.0f;    /* one character's cell across */
static const float ROW_STEP      = 38.0f;    /* one row of the chart to the next */
static const float CHART_SIZE    = 18.0f;    /* the chart's cap height */
static const int   CHART_COLUMNS = 24;       /* 24 cells of 25: a column's 600 units */
static const float LABEL_SIZE    = 15.0f;
static const float INFO_X        = 40.0f;
static const float INFO_Y        = 316.0f;   /* the width / lines line and the slider */
static const float INFO_SIZE     = 18.0f;
static const float SLIDER_X0     = 1180.0f;  /* the size slider's track */
static const float SLIDER_X1     = 1840.0f;
static const float SLIDER_Y      = 326.0f;
static const float SLIDER_GRAB   = 26.0f;    /* how far above or below the track a press still drags it */
static const float BOX_TOP       = 362.0f;   /* the paragraph boxes */
static const float BOX_BOTTOM    = 965.0f;
static const float BOX_PAD       = 18.0f;    /* inside a box, round the text */
static const float WIDTH_MIN     = 80.0f;    /* the wrapping width's limits */
static const float WIDTH_MAX     = 564.0f;   /* a column's width less the padding */
static const float WIDTH_RATE    = 400.0f;   /* units a second at a full push of MOVE_X */
static const float LETTERS_MIN   = 10.0f;    /* the paragraphs' cap height limits */
static const float LETTERS_MAX   = 64.0f;
static const float LETTERS_START = 20.0f;
static const float LETTERS_RATE  = 28.0f;    /* units a second at a full push of the arrows */
static const float WHEEL_STEP    = 2.0f;     /* units a notch of the wheel */
static const float STYLE_LABEL_X = 40.0f;    /* the styled page: each row's name */
static const float STYLE_X       = 350.0f;   /* ... and the first face's sample */
static const float STYLE_STEP    = 525.0f;   /* one face's sample to the next */
static const float STYLE_NAME_Y  = 150.0f;   /* each face's name, big, in the title style */
static const float STYLE_NAME    = 64.0f;    /* ... at this cap height */
static const float STYLE_TOP     = 384.0f;   /* the first row (under the slider) */
static const float STYLE_ROW     = 58.0f;
static const float STYLE_SCALE   = 1.3f;     /* a sample's size, as a multiple of the slider's */
static const float STYLE_MAX     = 28.0f;    /* ... but no bigger: the display face's sample must fit its column */
static const float HELP_Y        = 985.0f;   /* above the labs' own DEMO line at the bottom */
static const float HELP_SIZE     = 18.0f;

/* Colours: art direction, so they stay in code. */
static const Color LABEL    = { 0.55f, 0.7f, 0.85f, 1.0f };
static const Color BASELINE = { 0.12f, 0.18f, 0.3f, 1.0f };
static const Color BOX      = { 0.25f, 0.4f, 0.6f, 1.0f };
static const Color HANDLE   = { 1.0f, 0.85f, 0.3f, 1.0f };
static const Color TEXT     = { 0.85f, 0.92f, 1.0f, 1.0f };
static const Color WARM     = { 1.0f, 0.35f, 0.15f, 1.0f };   /* the low end of the styled page's gradient */
static const Color SHADE    = { 0.0f, 0.25f, 0.5f, 0.9f };    /* its shadow: a colour, so it shows on the dark field */

/* One face's column: its colour and the title above its chart. An array of
 * structs indexed by the VecFontFace enum ([VECFONT_ROUND] = ... names the
 * entry by its index). */
typedef struct FaceColumn {
    Color       color;
    const char *title;   /* a string literal: read-only, alive for the whole run */
    const char *name;
} FaceColumn;
static const FaceColumn FACES[VECFONT_FACE_COUNT] = {
    [VECFONT_DISPLAY] = { { 0.3f, 0.9f, 1.0f, 1.0f }, "DISPLAY: THE ENGINE'S LOOK, ONE WIDTH", "DISPLAY" },
    [VECFONT_READING] = { { 1.0f, 0.55f, 0.9f, 1.0f }, "Reading: finer, each glyph its own width", "Reading" },
    [VECFONT_ROUND]   = { { 0.55f, 1.0f, 0.6f, 1.0f }, "Round: true curves, for worlds and interfaces", "Round" },
};

/* The paragraph: mixed case, every sign the font has, a word too long for a
 * narrow box (hard-broken) and a '\n' (a new paragraph). A string literal:
 * read-only, alive for the whole run. */
static const char PARAGRAPH[] =
    "The quick brown fox jumps over the lazy dog; THE FIVE BOXING WIZARDS JUMP QUICKLY! "
    "\"Quotes\", 'apostrophes', (brackets) [square] {curly} <angle>, 50% of #3 @ $4.99 & "
    "~1/2 a^2 + b*c = d_e | f\\g `tick`? A word wider than the box, like "
    "Pneumonoultramicroscopicsilicovolcanoconiosis, is broken where it must be.\n"
    "A new line starts a new paragraph: 0123456789.";

/* The styled page's line, and what each of its rows is called. */
static const char SAMPLE[] = "Styled Text 123";
enum { STYLE_ROWS = 11 };
static const char *const STYLE_NAMES[STYLE_ROWS] = {
    "Plain", "Bold: weight 1.8", "Light: weight 0.6", "Italic: slant 0.2", "Gradient: color_low",
    "Shadow", "Wide: spacing 1", "Flat: glow 1", "Glowing: glow 3.5", "Turned: rotation -0.12", "All of them: a title",
};

/* The left edge of 'face's column. */
static float column_left(int face)
{
    return COLUMN_X + COLUMN_STEP * (float)face;
}

/* True when the pointer is over the size slider (where a press drags it). */
static bool on_slider(const Input *in)
{
    return in->mouse_seen && in->mouse_x >= SLIDER_X0 - SLIDER_GRAB && in->mouse_x <= SLIDER_X1 + SLIDER_GRAB &&
           SDL_fabsf(in->mouse_y - SLIDER_Y) <= SLIDER_GRAB;
}

/* Counts the lines each face's paragraph needs (NULL and 0: count only, write none). */
static void count_lines(LabVecfont *s)
{
    for (int f = 0; f < VECFONT_FACE_COUNT; f++) {
        s->lines[f] = vecfont_wrap((VecFontFace)f, PARAGRAPH, s->size, s->width, NULL, 0);
    }
}

static void lab_vecfont_start(LabVecfont *s, Uint64 seed)
{
    (void)seed;   /* nothing random here */
    s->width = s->prev_width = WIDTH_MAX;
    s->size = s->prev_size = LETTERS_START;
    s->page = 0;
    s->switches = 0;
    count_lines(s);
}

static void lab_vecfont_update(LabVecfont *s, const LabTick *t)
{
    const Input *in = t->in;
    s->prev_width = s->width;
    s->prev_size = s->size;

    /* The width: MOVE_X pushes it; the pointer moving in a box puts that
     * box's right edge under it (the three boxes are one width). */
    s->width += in->move_x * WIDTH_RATE * t->dt;
    if (s->page == 0 && in->mouse_seen && in->mouse_moved && in->mouse_y >= BOX_TOP && in->mouse_x >= COLUMN_X) {
        const int column = SDL_min((int)((in->mouse_x - COLUMN_X) / COLUMN_STEP), VECFONT_FACE_COUNT - 1);
        s->width = in->mouse_x - column_left(column) - BOX_PAD;
    }
    s->width = SDL_clamp(s->width, WIDTH_MIN, WIDTH_MAX);

    /* The size: the arrows and W / S (up is -1 on both axes, and up makes
     * it bigger), the wheel, or the slider while the left button holds it. */
    s->size -= (in->axis[AXIS_LOOK_Y] + in->move_y) * LETTERS_RATE * t->dt;
    s->size += in->wheel * WHEEL_STEP;
    const bool dragging = in->mouse_down[INPUT_MOUSE_LEFT] && on_slider(in);
    if (dragging) {
        const float along = SDL_clamp((in->mouse_x - SLIDER_X0) / (SLIDER_X1 - SLIDER_X0), 0.0f, 1.0f);
        s->size = LETTERS_MIN + along * (LETTERS_MAX - LETTERS_MIN);
    }
    s->size = SDL_clamp(s->size, LETTERS_MIN, LETTERS_MAX);

    /* FIRE turns the page, unless the press was a click on the slider. */
    if (input_pressed(in, ACTION_FIRE) && !(in->from_mouse[ACTION_FIRE] && on_slider(in))) {
        s->page = 1 - s->page;
        s->switches++;
        lab_emit(t, EVT_LAB_PING, s->page, (float)GAME_WIDTH * 0.5f);
    }
    count_lines(s);
}

/* One face's chart: '!' to '~' in rows of CHART_COLUMNS, each glyph centred
 * in its cell, a faint baseline under each row. */
static void draw_chart(Renderer *r, VecFontFace face, float left, Color color)
{
    const int first = '!', last = '~';
    const int rows = (last - first) / CHART_COLUMNS + 1;
    for (int row = 0; row < rows; row++) {
        const float top = CHART_TOP + ROW_STEP * (float)row;
        const float base = top + CHART_SIZE;   /* the baseline: one cap height below the top */
        neon_line(r, vec2(left, base), vec2(left + CELL_W * (float)CHART_COLUMNS, base), 1.0f, BASELINE);
        for (int col = 0; col < CHART_COLUMNS; col++) {
            const int ch = first + row * CHART_COLUMNS + col;
            if (ch > last) break;
            const char one[2] = { (char)ch, '\0' };   /* a one-character C string on the stack */
            font_draw_face_text(r, face, one, vec2(left + CELL_W * ((float)col + 0.5f), top), CHART_SIZE,
                                FONT_ALIGN_CENTER, color);
        }
    }
}

/* The size slider: its track, the knob at the size, and the size in words. */
static void draw_slider(Renderer *r, float size)
{
    const float along = (size - LETTERS_MIN) / (LETTERS_MAX - LETTERS_MIN);
    const float knob = SLIDER_X0 + along * (SLIDER_X1 - SLIDER_X0);
    neon_line(r, vec2(SLIDER_X0, SLIDER_Y), vec2(SLIDER_X1, SLIDER_Y), 2.0f, BOX);
    neon_line(r, vec2(SLIDER_X0, SLIDER_Y), vec2(knob, SLIDER_Y), 3.0f, HANDLE);
    neon_ngon(r, vec2(knob, SLIDER_Y), 11.0f, 4, 0.0f, 2.5f, HANDLE);
    char text[32];   /* snprintf never writes past 'sizeof text' bytes */
    snprintf(text, sizeof text, "Size: %.0f", (double)size);
    font_draw_face_text(r, VECFONT_ROUND, text, vec2(SLIDER_X0 - 30.0f, INFO_Y), INFO_SIZE, FONT_ALIGN_RIGHT, LABEL);
}

/* One face's box (its left edge at 'left'), its handle, and the paragraph
 * wrapped into it: the lines that fit. Returns how many lines it drew. */
static int draw_paragraph(Renderer *r, VecFontFace face, float left, float width, float size)
{
    const float right = left + width + 2.0f * BOX_PAD;
    neon_line(r, vec2(left, BOX_TOP), vec2(right, BOX_TOP), 1.5f, BOX);
    neon_line(r, vec2(left, BOX_BOTTOM), vec2(right, BOX_BOTTOM), 1.5f, BOX);
    neon_line(r, vec2(left, BOX_TOP), vec2(left, BOX_BOTTOM), 1.5f, BOX);
    neon_line(r, vec2(right, BOX_TOP), vec2(right, BOX_BOTTOM), 3.0f, HANDLE);   /* the edge that moves */

    const float top = BOX_TOP + BOX_PAD;
    const float step = vecfont_line_height(face, size);
    /* Lines that fit: the last one's descenders (size / 3 under its
     * baseline) must stay inside the box. */
    const float room = BOX_BOTTOM - BOX_PAD - top - size * (4.0f / 3.0f);
    const int fit = room < 0.0f ? 0 : (int)(room / step) + 1;
    /* The spans live on the stack for this call; they point into PARAGRAPH. */
    VecFontSpan lines[VECFONT_LAB_MAX_LINES];
    const int need = vecfont_wrap(face, PARAGRAPH, size, width, lines, VECFONT_LAB_MAX_LINES);
    const int shown = SDL_min(SDL_min(need, VECFONT_LAB_MAX_LINES), fit);
    for (int i = 0; i < shown; i++) {
        font_draw_face_span(r, face, PARAGRAPH + lines[i].start, lines[i].length,
                            vec2(left + BOX_PAD, top + step * (float)i), size, FONT_ALIGN_LEFT, TEXT);
    }
    return shown;
}

/* The faces' page: a title, a chart and a box of text for each face, and a
 * line of numbers: the width, and the lines each face needs (and how many
 * of them its box holds). */
static void draw_faces(Renderer *r, float width, float size)
{
    int need[VECFONT_FACE_COUNT], shown[VECFONT_FACE_COUNT];
    for (int f = 0; f < VECFONT_FACE_COUNT; f++) {
        const VecFontFace face = (VecFontFace)f;
        const float left = column_left(f);
        font_draw_face_text(r, face, FACES[f].title, vec2(left, CHART_LABEL_Y), LABEL_SIZE, FONT_ALIGN_LEFT, LABEL);
        draw_chart(r, face, left, FACES[f].color);
        shown[f] = draw_paragraph(r, face, left, width, size);
        need[f] = vecfont_wrap(face, PARAGRAPH, size, width, NULL, 0);
    }
    char text[128];
    snprintf(text, sizeof text, "Width: %.0f   Lines: display %d (%d in the box), reading %d (%d), round %d (%d)",
             (double)width, need[VECFONT_DISPLAY], shown[VECFONT_DISPLAY], need[VECFONT_READING],
             shown[VECFONT_READING], need[VECFONT_ROUND], shown[VECFONT_ROUND]);
    font_draw_face_text(r, VECFONT_ROUND, text, vec2(INFO_X, INFO_Y), INFO_SIZE, FONT_ALIGN_LEFT, LABEL);
}

/* The FontStyle of the styled page's row 'row' (STYLE_NAMES names them) in
 * 'face' and 'color'. A style is a small struct returned by value; a field
 * left alone is zero, the plain choice. */
static FontStyle style_of(int row, VecFontFace face, Color color)
{
    FontStyle st = font_style(face, color);
    const bool all = row == STYLE_ROWS - 1;   /* the last row: everything at once */
    if (row == 1 || all) st.weight = 1.8f;
    if (all) st.round = true;   /* round ends: the big titles' bold curves and corners join smoothly */
    if (row == 2) st.weight = 0.6f;
    if (row == 3 || all) st.slant = 0.2f;
    if (row == 4 || all) st.color_low = WARM;
    if (row == 5 || all) st.shadow = SHADE;
    if (row == 6) st.spacing = 1.0f;
    if (row == 7) st.glow = 1.0f;
    if (row == 8) st.glow = 3.5f;
    if (row == 9) st.rotation = -0.12f;   /* the whole line tipped up to the right, about its left end */
    return st;
}

/* The styled page: each face's name, big, as a title; under it SAMPLE in
 * every face (across) and every style (down). */
static void draw_styles(Renderer *r, float size)
{
    const float sample = SDL_min(size * STYLE_SCALE, STYLE_MAX);
    font_draw_face_text(r, VECFONT_ROUND, "Styled text: one FontStyle a row (render/font.h), in each face", vec2(INFO_X, INFO_Y),
                        INFO_SIZE, FONT_ALIGN_LEFT, LABEL);
    for (int f = 0; f < VECFONT_FACE_COUNT; f++) {
        const float left = STYLE_X + STYLE_STEP * (float)f;
        const FontStyle title = style_of(STYLE_ROWS - 1, (VecFontFace)f, FACES[f].color);
        font_draw_styled(r, FACES[f].name, vec2(left, STYLE_NAME_Y), STYLE_NAME, FONT_ALIGN_LEFT, &title);
        for (int row = 0; row < STYLE_ROWS; row++) {
            const FontStyle st = style_of(row, (VecFontFace)f, FACES[f].color);
            font_draw_styled(r, SAMPLE, vec2(left, STYLE_TOP + STYLE_ROW * (float)row), sample, FONT_ALIGN_LEFT, &st);
        }
    }
    for (int row = 0; row < STYLE_ROWS; row++) {
        font_draw_face_text(r, VECFONT_ROUND, STYLE_NAMES[row], vec2(STYLE_LABEL_X, STYLE_TOP + STYLE_ROW * (float)row + 6.0f),
                            INFO_SIZE, FONT_ALIGN_LEFT, LABEL);
    }
}

static void lab_vecfont_draw(const LabVecfont *s, Renderer *r, float alpha, float time)
{
    (void)time;
    const float width = s->prev_width + (s->width - s->prev_width) * alpha;
    const float size = s->prev_size + (s->size - s->prev_size) * alpha;
    draw_slider(r, size);
    if (s->page == 0) {
        draw_faces(r, width, size);
    } else {
        draw_styles(r, size);
    }
    font_draw_face_text(r, VECFONT_ROUND,
                        s->page == 0 ? "Pointer in a box or A / D: width.   Slider, wheel, arrows or W / S: size.   FIRE: styled text."
                                     : "Slider, wheel, arrows or W / S: size.   FIRE: the three faces.",
                        vec2((float)GAME_WIDTH * 0.5f, HELP_Y), HELP_SIZE, FONT_ALIGN_CENTER, LABEL);
}

/* The bot's targets: a triangle wave from 'lo' to 'hi' and back over
 * 'period' ticks, so the lab sweeps through narrow, wide, small and big. */
static float triangle(Uint64 tick, Uint64 period, float lo, float hi)
{
    const float phase = (float)(tick % period) / (float)period;   /* 0..1 */
    const float up = phase < 0.5f ? phase * 2.0f : 2.0f - phase * 2.0f;
    return lo + (hi - lo) * up;
}

static void lab_vecfont_bot(const LabVecfont *s, Input *in, Uint64 tick)
{
    /* Push MOVE_X and the arrows towards the targets, harder the further off. */
    const float want_width = triangle(tick + 300, 600, 220.0f, 564.0f);
    const float want_size = triangle(tick + 70, 420, 16.0f, 34.0f);
    in->axis[AXIS_MOVE_X] = SDL_clamp((want_width - s->width) / 200.0f, -1.0f, 1.0f);
    in->axis[AXIS_LOOK_Y] = SDL_clamp((s->size - want_size) / 6.0f, -1.0f, 1.0f);   /* up (-1) makes it bigger */
    in->down[ACTION_FIRE] = (tick % 240) >= 120 && (tick % 240) < 123;   /* a page every four seconds, from the second on */
}

/* ---- Registration: this file is the whole lab ---------------------------------- */
LAB_DEFINE(vecfont, LabVecfont, "VECFONT", "EVERY ASCII CHARACTER IN THREE FACES, WRAPPED AND STYLED", "ui", NULL);
