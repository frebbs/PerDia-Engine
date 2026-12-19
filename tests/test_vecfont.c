/* =============================================================================
 * tests/test_vecfont.c: the vector font (render/vecfont.h, render/font.h)
 *
 * The pure half, headless: every printable character has strokes, well
 * formed and inside its box, in every face; a space and control characters
 * have none; widths add up; wrapping breaks at spaces, keeps within the
 * width (hard-breaking only a word too long for a line), honours '\n',
 * stops writing at the caller's maximum and counts what it needs; the empty
 * string; which texts are drawable. The round face's own: it is
 * proportional, its lower case is lower case, its table's quarter units are
 * read right, and its rings are closed chains of short chords.
 *
 * The drawing half, into a renderer that only collects vertices (no window,
 * no GPU): font_draw_text gives, vertex for vertex, what the engine's font
 * drew up to engine 0.35 for every character that font had (its table and
 * its drawing loop are written out here as they were), so text in capitals
 * looks exactly as it did; a span draws what the same text does; control
 * characters draw nothing.
 * ============================================================================= */

#include "test_common.h"

#include <math.h>
#include <SDL3/SDL.h>
#include "render/font.h"
#include "render/layer.h"
#include "render/neon.h"
#include "render/renderer.h"
#include "render/vecfont.h"
#include "render/vecfont_glyphs.h"

static const VecFontFace FACES[VECFONT_FACE_COUNT] = {VECFONT_DISPLAY, VECFONT_READING, VECFONT_ROUND};

/* A line of dialogue, with the punctuation the font up to engine 0.35 lacked. */
static const char *const SCRIPT_LINE =
    "A Square! What's this about representing A Line? \"I haven't taken her "
    "case yet; I'm meeting her (this afternoon).\" - Go to your room, Hex!";

/* True if a and b differ by less than a ten-thousandth of their size. */
static bool near(float a, float b)
{
    return fabsf(a - b) <= 1e-4f * (1.0f + fabsf(a) + fabsf(b));
}

/* How many tokens a raw stroke string has (tokens are split by one space). */
static int count_tokens(const char *s)
{
    if (s[0] == '\0') {
        return 0;
    }
    int n = 1;
    for (; *s != '\0'; s++) {
        if (*s == ' ') {
            n++;
        }
    }
    return n;
}

/* ---- Glyphs ----------------------------------------------------------- */

static void test_every_glyph_has_strokes_inside_its_box(void)
{
    for (int f = 0; f < VECFONT_FACE_COUNT; f++) {
        VecFontFace face = FACES[f];
        for (int ch = '!'; ch <= '~'; ch++) {
            VecFontGlyph g = vecfont_glyph_data(face, ch);
            REQUIRE(g.strokes != NULL);
            VecFontSegment segs[VECFONT_MAX_SEGMENTS];
            int n = vecfont_glyph_strokes(face, ch, segs, VECFONT_MAX_SEGMENTS);
            if (n < 1 || n > VECFONT_MAX_SEGMENTS || n != count_tokens(g.strokes)) {
                fprintf(stderr, "  face %d glyph '%c': %d strokes\n", f, ch, n);
            }
            CHECK(n >= 1);
            CHECK(n <= VECFONT_MAX_SEGMENTS);
            CHECK(n == count_tokens(g.strokes));   /* every token read: no typo */
            float w = vecfont_glyph_width(face, ch);
            CHECK(w >= 0.0f && w <= (float)VECFONT_MAX_WIDTH);
            if (face == VECFONT_DISPLAY) {
                CHECK(w == (float)VECFONT_MAX_WIDTH);
            }
            for (int s = 0; s < n && s < VECFONT_MAX_SEGMENTS; s++) {
                const VecFontSegment *g2 = &segs[s];
                bool inside = g2->x1 >= 0.0f && g2->x1 <= w && g2->x2 >= 0.0f && g2->x2 <= w &&
                              g2->y1 >= 0.0f && g2->y1 <= (float)VECFONT_BOTTOM_ROW &&
                              g2->y2 >= 0.0f && g2->y2 <= (float)VECFONT_BOTTOM_ROW;
                if (!inside) {
                    fprintf(stderr, "  face %d glyph '%c' stroke %d outside its box\n", f, ch, s);
                }
                CHECK(inside);
            }
        }
    }
}

static void test_space_and_control_characters(void)
{
    for (int f = 0; f < VECFONT_FACE_COUNT; f++) {
        CHECK(vecfont_glyph_strokes(FACES[f], ' ', NULL, 0) == 0);
        CHECK(vecfont_glyph_width(FACES[f], ' ') > 0.0f);
        CHECK(vecfont_glyph_strokes(FACES[f], '\n', NULL, 0) == 0);
        CHECK(vecfont_glyph_width(FACES[f], '\n') == 0.0f);
        CHECK(vecfont_glyph_strokes(FACES[f], 127, NULL, 0) == 0);
        /* A byte past ASCII is drawn as '?' (so a missing character shows). */
        CHECK(vecfont_glyph_strokes(FACES[f], 200, NULL, 0) ==
              vecfont_glyph_strokes(FACES[f], '?', NULL, 0));
        CHECK(vecfont_glyph_width(FACES[f], 200) == vecfont_glyph_width(FACES[f], '?'));
    }
}

static void test_glyph_strokes_respects_max(void)
{
    VecFontSegment segs[2] = {{-1, -1, -1, -1}, {-1, -1, -1, -1}};
    /* 'E' has four strokes in the display face; room for one is given. */
    CHECK(vecfont_glyph_strokes(VECFONT_DISPLAY, 'E', segs, 1) == 4);
    CHECK(segs[0].x1 == 4.0f && segs[0].y1 == 0.0f && segs[0].x2 == 0.0f);
    CHECK(segs[1].x1 == -1.0f);   /* untouched */
}

static void test_chain_tokens(void)
{
    /* The reading 'L' is "0006 36": (0,0)-(0,6), then on to (3,6). */
    VecFontSegment segs[VECFONT_MAX_SEGMENTS];
    REQUIRE(vecfont_glyph_strokes(VECFONT_READING, 'L', segs, VECFONT_MAX_SEGMENTS) == 2);
    CHECK(segs[1].x1 == 0.0f && segs[1].y1 == 6.0f);
    CHECK(segs[1].x2 == 3.0f && segs[1].y2 == 6.0f);
}

static void test_descenders_reach_below_the_baseline(void)
{
    const char *letters = "gjpqy";
    for (int f = 0; f < VECFONT_FACE_COUNT; f++) {
        for (const char *p = letters; *p != '\0'; p++) {
            VecFontSegment segs[VECFONT_MAX_SEGMENTS];
            int n = vecfont_glyph_strokes(FACES[f], *p, segs, VECFONT_MAX_SEGMENTS);
            float lowest = 0.0f;
            for (int s = 0; s < n; s++) {
                lowest = fmaxf(lowest, fmaxf(segs[s].y1, segs[s].y2));
            }
            CHECK(lowest > (float)VECFONT_BASELINE_ROW);
        }
    }
}

/* ---- The round face ---------------------------------------------------- */

/* The strokes of 'ch' in the round face into 'segs' (room for
 * VECFONT_MAX_SEGMENTS); returns how many. */
static int round_strokes(int ch, VecFontSegment *segs)
{
    const int n = vecfont_glyph_strokes(VECFONT_ROUND, ch, segs, VECFONT_MAX_SEGMENTS);
    return n > VECFONT_MAX_SEGMENTS ? VECFONT_MAX_SEGMENTS : n;
}

/* The highest point (the smallest y: y grows down) of a glyph's strokes. */
static float top_of(const VecFontSegment *segs, int n)
{
    float top = (float)VECFONT_BOTTOM_ROW;
    for (int s = 0; s < n; s++) {
        top = fminf(top, fminf(segs[s].y1, segs[s].y2));
    }
    return top;
}

static void test_round_is_proportional_with_a_lower_case(void)
{
    const VecFontFace f = VECFONT_ROUND;
    VecFontSegment segs[VECFONT_MAX_SEGMENTS];
    CHECK(!vecfont_metrics(f)->fixed_width);
    CHECK(vecfont_glyph_width(f, 'i') < vecfont_glyph_width(f, 'n'));
    CHECK(vecfont_glyph_width(f, 'n') < vecfont_glyph_width(f, 'm'));
    CHECK(vecfont_glyph_width(f, 'l') < vecfont_glyph_width(f, 'W'));
    for (int ch = 'a'; ch <= 'z'; ch++) {
        /* Its own strokes, not the capital's ('A' - 'a' is the same step for every letter). */
        CHECK(strcmp(vecfont_glyph_data(f, ch).strokes, vecfont_glyph_data(f, ch + ('A' - 'a')).strokes) != 0);
        /* Every capital stands on the cap height. */
        CHECK(top_of(segs, round_strokes(ch + ('A' - 'a'), segs)) == 0.0f);
    }
    /* Lower case without an ascender starts at the x-height, not above. */
    for (const char *p = "aceimnorsuvwxz"; *p != '\0'; p++) {
        if (*p == 'i') continue;   /* its dot is above */
        CHECK(top_of(segs, round_strokes(*p, segs)) == (float)VECFONT_X_HEIGHT_ROW);
    }
}

static void test_round_reads_quarter_units(void)
{
    VecFontSegment segs[VECFONT_MAX_SEGMENTS];
    /* 'I' is one stroke, "000o": 'o' is 24 in base 36, 24 quarters are 6 units. */
    REQUIRE(strcmp(vecfont_glyph_data(VECFONT_ROUND, 'I').strokes, "000o") == 0);
    REQUIRE(round_strokes('I', segs) == 1);
    CHECK(segs[0].x1 == 0.0f && segs[0].y1 == 0.0f && segs[0].x2 == 0.0f && segs[0].y2 == 6.0f);
    /* Every coordinate of every glyph is a whole number of quarters, and
     * some glyph uses the points between the grid's lines. */
    bool between = false;
    for (int ch = '!'; ch <= '~'; ch++) {
        const int n = round_strokes(ch, segs);
        for (int s = 0; s < n; s++) {
            const float c[4] = { segs[s].x1, segs[s].y1, segs[s].x2, segs[s].y2 };
            for (int k = 0; k < 4; k++) {
                CHECK(c[k] * 4.0f == floorf(c[k] * 4.0f));
                if (c[k] != floorf(c[k])) between = true;
            }
        }
        /* The width too: a whole number of quarters. */
        const float w = vecfont_glyph_width(VECFONT_ROUND, ch);
        CHECK(w * 4.0f == floorf(w * 4.0f));
    }
    CHECK(between);
    /* The other two faces stay on whole units. */
    for (int ch = '!'; ch <= '~'; ch++) {
        const int n = vecfont_glyph_strokes(VECFONT_READING, ch, segs, VECFONT_MAX_SEGMENTS);
        for (int s = 0; s < n && s < VECFONT_MAX_SEGMENTS; s++) {
            CHECK(segs[s].x1 == floorf(segs[s].x1) && segs[s].y2 == floorf(segs[s].y2));
        }
    }
}

static void test_round_rings_are_chains_of_short_chords(void)
{
    /* 'o', 'O' and '0' are one closed curve each: every chord starts where
     * the last ended, the last ends where the first began, none is long
     * (a tall 'O' has short straight sides: its curve is fuller than an ellipse),
     * and none turns sharply from the one before (a corner would show). The
     * ring touches all four sides of its box. */
    for (const char *p = "oO0"; *p != '\0'; p++) {
        VecFontSegment segs[VECFONT_MAX_SEGMENTS];
        const int n = round_strokes(*p, segs);
        REQUIRE(n >= 10);
        const float w = vecfont_glyph_width(VECFONT_ROUND, *p);
        float lo_x = 99.0f, hi_x = -99.0f, lo_y = 99.0f, hi_y = -99.0f;
        for (int s = 0; s < n; s++) {
            const VecFontSegment *a = &segs[s];
            const VecFontSegment *b = &segs[(s + 1) % n];   /* the next chord; after the last, the first */
            CHECK(a->x2 == b->x1 && a->y2 == b->y1);
            const float ax = a->x2 - a->x1, ay = a->y2 - a->y1, bx = b->x2 - b->x1, by = b->y2 - b->y1;
            CHECK(hypotf(ax, ay) <= 3.0f);   /* the longest: the straight part of a tall ring's side, half its height */
            /* The cosine of the turn between two chords: above 0.7 is under 45 degrees. */
            CHECK((ax * bx + ay * by) / (hypotf(ax, ay) * hypotf(bx, by)) > 0.7f);
            lo_x = fminf(lo_x, a->x1); hi_x = fmaxf(hi_x, a->x1);
            lo_y = fminf(lo_y, a->y1); hi_y = fmaxf(hi_y, a->y1);
        }
        CHECK(lo_x == 0.0f && hi_x == w && hi_y == (float)VECFONT_BASELINE_ROW);
        CHECK(lo_y == (*p == 'o' ? (float)VECFONT_X_HEIGHT_ROW : 0.0f));
    }
}

/* ---- Measuring -------------------------------------------------------- */

static void test_display_widths_are_the_old_font_widths(void)
{
    /* Up to engine 0.35: n glyphs took n * 6 - 2 units, a unit being size / 6. */
    const float size = 30.0f;
    CHECK(near(vecfont_text_width(VECFONT_DISPLAY, "OLD FONT", size), (8.0f * 6.0f - 2.0f) * 5.0f));
    CHECK(near(font_text_width("OLD FONT", size), (8.0f * 6.0f - 2.0f) * 5.0f));
    CHECK(near(vecfont_unit(size), 5.0f));
}

static void test_widths_add_up(void)
{
    const float size = 24.0f;
    for (int f = 0; f < VECFONT_FACE_COUNT; f++) {
        VecFontFace face = FACES[f];
        const float unit = vecfont_unit(size);
        const float gap  = vecfont_metrics(face)->gap * unit;
        CHECK(vecfont_text_width(face, "", size) == 0.0f);
        CHECK(near(vecfont_text_width(face, "i", size), vecfont_glyph_width(face, 'i') * unit));
        CHECK(near(vecfont_text_width(face, "ab", size),
                   vecfont_text_width(face, "a", size) + gap + vecfont_text_width(face, "b", size)));
        /* Any split of a string: the halves plus one gap make the whole. */
        const char *s = SCRIPT_LINE;
        int len = (int)strlen(s);
        float whole = vecfont_text_width(face, s, size);
        for (int k = 1; k < len; k += 7) {
            float halves = vecfont_span_width(face, s, k, size) + gap +
                           vecfont_span_width(face, s + k, len - k, size);
            CHECK(near(whole, halves));
        }
        /* The sum of the glyphs, glyph by glyph. */
        float sum = 0.0f;
        for (int i = 0; i < len; i++) {
            sum += vecfont_glyph_width(face, (unsigned char)s[i]) * unit;
        }
        CHECK(near(whole, sum + gap * (float)(len - 1)));
        /* A control character adds nothing, not even a gap. */
        CHECK(near(vecfont_text_width(face, "a\nb", size), vecfont_text_width(face, "ab", size)));
        /* span_width stops at a '\0' even when told a longer length. */
        CHECK(near(vecfont_span_width(face, "ab", 50, size), vecfont_text_width(face, "ab", size)));
        CHECK(near(vecfont_line_height(face, size), vecfont_metrics(face)->line_rows * unit));
    }
    /* The reading face is proportional: an 'i' is narrower than an 'm'. */
    CHECK(vecfont_glyph_width(VECFONT_READING, 'i') < vecfont_glyph_width(VECFONT_READING, 'm'));
}

/* ---- Wrapping --------------------------------------------------------- */

/* Checks the spans 'lines' (n of them) of 'text' wrapped at 'max_width':
 * in order, never wider than the width unless a lone piece of a word too
 * long, broken only at spaces or '\n' (or inside such a word), and between
 * them they hold every character that is not a space or '\n'. */
static void check_wrap(VecFontFace face, const char *text, float size, float max_width,
                       const VecFontSpan *lines, int n)
{
    int covered = 0;   /* characters that are not spaces or '\n', found in spans */
    int prev_end = 0;
    for (int i = 0; i < n; i++) {
        const VecFontSpan *l = &lines[i];
        REQUIRE(l->start >= prev_end && l->start >= 0);   /* also keeps text[] below from reading before the text */
        for (int k = prev_end; k < l->start; k++) {
            CHECK(text[k] == ' ' || text[k] == '\n');   /* only breaks between lines */
        }
        bool has_space = false;
        for (int k = 0; k < l->length; k++) {
            CHECK(text[l->start + k] != '\n');
            if (text[l->start + k] == ' ') {
                has_space = true;
            } else {
                covered++;
            }
        }
        float w = vecfont_span_width(face, text + l->start, l->length, size);
        int end = l->start + l->length;
        bool at_break = text[end] == ' ' || text[end] == '\n' || text[end] == '\0';
        if (w > max_width) {
            CHECK(l->length == 1);   /* only a single character can be wider */
        }
        if (!at_break) {
            /* Broken inside a word: only a word too long for a line alone,
             * where the line is full or just after a dash, slash ... in it. */
            CHECK(!has_space);
            const char c = text[end - 1];
            const bool sensible = c == '-' || c == '/' || c == '_' || c == '.' || c == ',' || c == ')' || c == ']' || c == '=';
            CHECK(sensible || vecfont_span_width(face, text + l->start, l->length + 1, size) > max_width);
        }
        prev_end = end;
    }
    int expected = 0;
    for (const char *p = text; *p != '\0'; p++) {
        if (*p != ' ' && *p != '\n') {
            expected++;
        }
    }
    CHECK(covered == expected);
}

static void test_wrap_breaks_at_spaces(void)
{
    const float size = 20.0f;
    const float unit = vecfont_unit(size);
    VecFontSpan lines[256];
    /* Display face, fixed width: "aaa bbb" is 7 glyphs, 7 * 6 - 2 = 40 units. */
    int n = vecfont_wrap(VECFONT_DISPLAY, "aaa bbb ccc", size, 40.0f * unit, lines, 256);
    REQUIRE(n == 2);
    CHECK(lines[0].start == 0 && lines[0].length == 7);
    CHECK(lines[1].start == 8 && lines[1].length == 3);
    /* One unit narrower: "bbb" moves down too. */
    n = vecfont_wrap(VECFONT_DISPLAY, "aaa bbb ccc", size, 39.0f * unit, lines, 256);
    REQUIRE(n == 3);
    CHECK(lines[1].start == 4 && lines[1].length == 3);
    /* Several spaces at a break belong to no line; trailing spaces are dropped. */
    n = vecfont_wrap(VECFONT_DISPLAY, "aaa    bbb   ", size, 20.0f * unit, lines, 256);
    REQUIRE(n == 2);
    CHECK(lines[0].length == 3);
    CHECK(lines[1].start == 7 && lines[1].length == 3);

    /* The script line, every face, many widths: greedy and within the width. */
    for (int f = 0; f < VECFONT_FACE_COUNT; f++) {
        for (int w = 0; 3.0f + 7.5f * (float)w < 400.0f; w++) {
            const float max_width = (3.0f + 7.5f * (float)w) * unit;
            n = vecfont_wrap(FACES[f], SCRIPT_LINE, size, max_width, lines, 256);
            REQUIRE(n >= 1 && n <= 256);
            check_wrap(FACES[f], SCRIPT_LINE, size, max_width, lines, n);
            /* Greedy: the next line's first word would not have fitted. */
            for (int i = 0; i + 1 < n; i++) {
                int word = 0;
                const char *next = SCRIPT_LINE + lines[i + 1].start;
                while (next[word] != '\0' && next[word] != ' ') {
                    word++;
                }
                int joined = lines[i + 1].start + word - lines[i].start;
                CHECK(vecfont_span_width(FACES[f], SCRIPT_LINE + lines[i].start, joined, size) >
                      max_width);
            }
        }
    }
}

static void test_wrap_hard_breaks_a_long_word(void)
{
    const float size = 12.0f;
    const float unit = vecfont_unit(size);
    VecFontSpan lines[8];
    /* Four display glyphs are 22 units: "abcdefghij" in 4, 4 and 2. */
    int n = vecfont_wrap(VECFONT_DISPLAY, "abcdefghij", size, 22.0f * unit, lines, 8);
    REQUIRE(n == 3);
    CHECK(lines[0].start == 0 && lines[0].length == 4);
    CHECK(lines[1].start == 4 && lines[1].length == 4);
    CHECK(lines[2].start == 8 && lines[2].length == 2);
    /* A short word before a long one keeps its own line. */
    n = vecfont_wrap(VECFONT_DISPLAY, "ab abcdefghij", size, 22.0f * unit, lines, 8);
    REQUIRE(n == 4);
    CHECK(lines[0].length == 2);
    CHECK(lines[1].start == 3 && lines[1].length == 4);
    /* Narrower than one glyph: one character a line, and no empty lines. */
    n = vecfont_wrap(VECFONT_READING, "ab c", size, 0.5f * unit, lines, 8);
    REQUIRE(n == 3);
    CHECK(lines[0].length == 1 && lines[1].length == 1 && lines[2].length == 1);
    CHECK(lines[2].start == 3);
}

static void test_wrap_honours_newlines(void)
{
    VecFontSpan lines[8];
    int n = vecfont_wrap(VECFONT_READING, "a\n\nb", 10.0f, 1000.0f, lines, 8);
    REQUIRE(n == 3);
    CHECK(lines[0].start == 0 && lines[0].length == 1);
    CHECK(lines[1].length == 0);
    CHECK(lines[2].start == 3 && lines[2].length == 1);
    /* A '\n' at the very end starts no line. */
    CHECK(vecfont_wrap(VECFONT_READING, "a\n", 10.0f, 1000.0f, lines, 8) == 1);
    /* No limit: lines end only at '\n'. */
    n = vecfont_wrap(VECFONT_READING, "one two three\nfour", 10.0f, 0.0f, lines, 8);
    REQUIRE(n == 2);
    CHECK(lines[0].length == 13);
    CHECK(lines[1].start == 14 && lines[1].length == 4);
    /* A wrap just before a '\n' does not add an empty line. */
    const float unit = vecfont_unit(10.0f);
    n = vecfont_wrap(VECFONT_DISPLAY, "aaa   \nccc", 10.0f, 22.0f * unit, lines, 8);
    REQUIRE(n == 2);
    CHECK(lines[0].length == 3);
    CHECK(lines[1].start == 7 && lines[1].length == 3);
}

static void test_wrap_respects_max_lines(void)
{
    VecFontSpan lines[4];
    for (int i = 0; i < 4; i++) {
        lines[i].start  = -7;
        lines[i].length = -7;
    }
    const float unit = vecfont_unit(10.0f);
    int need = vecfont_wrap(VECFONT_DISPLAY, "one two three four five", 10.0f, 28.0f * unit,
                            lines, 2);
    CHECK(need == 5);   /* every word its own line, all counted */
    CHECK(lines[1].start == 4 && lines[1].length == 3);
    CHECK(lines[2].start == -7 && lines[3].length == -7);   /* past the maximum: untouched */
    CHECK(vecfont_wrap(VECFONT_DISPLAY, "one two three four five", 10.0f, 28.0f * unit,
                       NULL, 0) == 5);
}

static void test_wrap_empty_string(void)
{
    VecFontSpan lines[2] = {{-7, -7}, {-7, -7}};
    CHECK(vecfont_wrap(VECFONT_READING, "", 10.0f, 100.0f, lines, 2) == 0);
    CHECK(lines[0].start == -7);
    CHECK(vecfont_wrap(VECFONT_READING, NULL, 10.0f, 100.0f, lines, 2) == 0);
}

static void test_drawable(void)
{
    CHECK(vecfont_drawable(NULL) && vecfont_drawable(""));
    CHECK(vecfont_drawable(SCRIPT_LINE));
    CHECK(vecfont_drawable(" !\"#$%&'()*+,-./0123456789:;<=>?@ABCDEFGHIJKLMNOPQRSTUVWXYZ[\\]^_`abcdefghijklmnopqrstuvwxyz{|}~"));
    CHECK(!vecfont_drawable("two\nlines"));
    CHECK(!vecfont_drawable("tab\there"));
    CHECK(!vecfont_drawable("caf\xc3\xa9"));   /* UTF-8: two bytes past ASCII */
    CHECK(!vecfont_drawable("\x7f"));
}

/* ---- Drawing ---------------------------------------------------------- */

static Renderer g_r;                             /* static: a Renderer is big */
static Vertex   g_old[RENDERER_MAX_VERTICES];    /* what the old font drew */
static Vertex   g_new[RENDERER_MAX_VERTICES];    /* what font_draw_text draws */

/* The engine's font up to engine 0.35 (render/font.c as it was): its table,
 * every character it had, and its drawing loop, written out unchanged. */
static const char *const OLD_GLYPHS[128] = {
    ['<'] = "4103 0345", ['>'] = "0143 4305", ['/'] = "0640", ['%'] = "0640 0001 3536",
    ['A'] = "0602 0220 2042 4246 0343", ['B'] = "0006 0030 3041 4142 4233 0333 3344 4445 4536 3606",
    ['C'] = "4000 0006 0646", ['D'] = "0006 0020 2042 4244 4426 2606", ['E'] = "4000 0006 0646 0333",
    ['F'] = "4000 0006 0333", ['G'] = "4000 0006 0646 4643 4323", ['H'] = "0006 4046 0343",
    ['I'] = "0040 2026 0646", ['J'] = "4046 4606 0604", ['K'] = "0006 0340 0346", ['L'] = "0006 0646",
    ['M'] = "0600 0023 2340 4046", ['N'] = "0600 0046 4640", ['O'] = "0040 4046 4606 0600",
    ['P'] = "0600 0040 4043 4303", ['Q'] = "0040 4046 4606 0600 2446", ['R'] = "0600 0040 4043 4303 2346",
    ['S'] = "4000 0003 0343 4346 4606", ['T'] = "0040 2026", ['U'] = "0006 0646 4640", ['V'] = "0026 2640",
    ['W'] = "0006 0623 2346 4640", ['X'] = "0046 4006", ['Y'] = "0023 4023 2326", ['Z'] = "0040 4006 0646",
    ['0'] = "0040 4046 4606 0600 0640", ['1'] = "1020 2026 0646", ['2'] = "0040 4043 4303 0306 0646",
    ['3'] = "0040 4046 4606 1343", ['4'] = "0003 0343 4046", ['5'] = "4000 0003 0343 4346 4606",
    ['6'] = "4000 0006 0646 4643 4303", ['7'] = "0040 4016", ['8'] = "0040 4046 4606 0600 0343",
    ['9'] = "0040 0003 0343 4046 4606", ['-'] = "1333", ['+'] = "1333 2224", ['.'] = "2526",
    [':'] = "2122 2425", ['!'] = "2024 2526",
};

static void old_draw_text(Renderer *r, const char *text, Vec2 pos, float size, FontAlign align, Color color)
{
    const float unit = size / 6.0f;
    const float thickness = SDL_max(2.0f, unit * 0.55f);
    const size_t n = strlen(text);
    const float width = n == 0 ? 0.0f : ((float)n * 6.0f - (6.0f - 4.0f)) * unit;
    float x = pos.x;
    if (align == FONT_ALIGN_CENTER) x -= width * 0.5f;
    else if (align == FONT_ALIGN_RIGHT) x -= width;
    for (const char *p = text; *p != '\0'; p++) {
        const char *s = OLD_GLYPHS[(unsigned char)*p & 127];
        while (s != NULL && s[0] && s[1] && s[2] && s[3]) {
            const Vec2 a = vec2(x + (float)(s[0] - '0') * unit, pos.y + (float)(s[1] - '0') * unit);
            const Vec2 b = vec2(x + (float)(s[2] - '0') * unit, pos.y + (float)(s[3] - '0') * unit);
            neon_line(r, a, b, thickness, color);
            s += 4;
            if (*s == ' ') s++;
        }
        x += 6.0f * unit;
    }
}

/* Draws 'text' with the old loop into g_old and with font_draw_text into
 * g_new; true when both gave the same vertices, byte for byte. */
static bool same_as_old(const char *text, float size, FontAlign align)
{
    const Color c = { 0.3f, 0.9f, 1.0f, 1.0f };
    Uint32 n_old = 0, n_new = 0;
    renderer_begin_collect(&g_r, g_old, RENDERER_MAX_VERTICES);
    old_draw_text(&g_r, text, vec2(311.5f, 97.25f), size, align, c);
    const Vertex *v_old = renderer_collected(&g_r, &n_old);
    renderer_begin_collect(&g_r, g_new, RENDERER_MAX_VERTICES);
    font_draw_text(&g_r, text, vec2(311.5f, 97.25f), size, align, c);
    const Vertex *v_new = renderer_collected(&g_r, &n_new);
    return v_old != NULL && v_new != NULL && n_old == n_new && n_old > 0 &&
           same_bytes(v_old, v_new, (size_t)n_new * sizeof *v_new);
}

static void test_capitals_draw_as_before(void)
{
    /* Every character the old font had, alone and together, at several sizes and alignments. */
    for (int ch = 0; ch < 128; ch++) {
        if (OLD_GLYPHS[ch] == NULL) continue;
        const char one[2] = { (char)ch, '\0' };
        CHECK(same_as_old(one, 24.0f, FONT_ALIGN_LEFT));
        /* The display table keeps the old strokes as they were written. */
        CHECK(strcmp(vecfont_glyph_data(VECFONT_DISPLAY, ch).strokes, OLD_GLYPHS[ch]) == 0);
    }
    const char *lines[] = { "PERDIA ENGINE 0.35", "SCORE: 12450  LIVES 3", "< PRESS FIRE >", "100% +5 -2 1/2 READY!" };
    const float sizes[] = { 7.0f, 24.0f, 130.0f };
    const FontAlign aligns[] = { FONT_ALIGN_LEFT, FONT_ALIGN_CENTER, FONT_ALIGN_RIGHT };
    for (int l = 0; l < 4; l++) {
        for (int s = 0; s < 3; s++) {
            for (int a = 0; a < 3; a++) CHECK(same_as_old(lines[l], sizes[s], aligns[a]));
        }
    }
}

/* How many vertices drawing 'text' in 'face' gives. */
static Uint32 drawn(VecFontFace face, const char *text)
{
    Uint32 n = 0;
    renderer_begin_collect(&g_r, g_new, RENDERER_MAX_VERTICES);
    font_draw_face_text(&g_r, face, text, vec2(100.0f, 100.0f), 30.0f, FONT_ALIGN_LEFT, (Color){ 1, 1, 1, 1 });
    renderer_collected(&g_r, &n);
    return n;
}

static void test_drawing_every_character(void)
{
    const Uint32 per_line = drawn(VECFONT_DISPLAY, "-");   /* '-' is one stroke */
    CHECK(per_line > 0);
    for (int f = 0; f < VECFONT_FACE_COUNT; f++) {
        for (int ch = '!'; ch <= '~'; ch++) {
            const char one[2] = { (char)ch, '\0' };
            const Uint32 lines = (Uint32)vecfont_glyph_strokes(FACES[f], ch, NULL, 0);
            CHECK(drawn(FACES[f], one) == lines * per_line);
        }
        CHECK(drawn(FACES[f], " ") == 0 && drawn(FACES[f], "\n\t") == 0 && drawn(FACES[f], "") == 0);
        CHECK(drawn(FACES[f], "\xc3") == drawn(FACES[f], "?"));   /* past ASCII: a '?' */
    }
    /* Lower case is its own, not the capitals any more. */
    CHECK(strcmp(vecfont_glyph_data(VECFONT_DISPLAY, 'e').strokes, vecfont_glyph_data(VECFONT_DISPLAY, 'E').strokes) != 0);
    /* A span draws what the same characters as a string draw. */
    Uint32 n_span = 0, n_text = 0;
    renderer_begin_collect(&g_r, g_old, RENDERER_MAX_VERTICES);
    font_draw_face_span(&g_r, VECFONT_READING, "Hello, world! and more", 13, vec2(50.0f, 60.0f), 20.0f, FONT_ALIGN_CENTER, (Color){ 1, 1, 1, 1 });
    const Vertex *span = renderer_collected(&g_r, &n_span);
    renderer_begin_collect(&g_r, g_new, RENDERER_MAX_VERTICES);
    font_draw_face_text(&g_r, VECFONT_READING, "Hello, world!", vec2(50.0f, 60.0f), 20.0f, FONT_ALIGN_CENTER, (Color){ 1, 1, 1, 1 });
    const Vertex *text = renderer_collected(&g_r, &n_text);
    REQUIRE(span != NULL && text != NULL);
    CHECK(n_span == n_text && n_span > 0 && same_bytes(span, text, (size_t)n_text * sizeof *text));
    /* NULL text draws nothing and does not crash. */
    renderer_begin_collect(&g_r, g_new, RENDERER_MAX_VERTICES);
    font_draw_face_text(&g_r, VECFONT_READING, NULL, vec2(0.0f, 0.0f), 20.0f, FONT_ALIGN_LEFT, (Color){ 1, 1, 1, 1 });
    font_draw_face_span(&g_r, VECFONT_READING, NULL, 5, vec2(0.0f, 0.0f), 20.0f, FONT_ALIGN_LEFT, (Color){ 1, 1, 1, 1 });
    Uint32 none = 0;
    renderer_collected(&g_r, &none);
    CHECK(none == 0);
}

/* ---- Styled text (FontStyle) --------------------------------------------------- */

static const Color ST_HIGH = { 1.0f, 0.8f, 0.2f, 1.0f };
static const Color ST_LOW  = { 1.0f, 0.2f, 0.1f, 1.0f };

/* Draws 'text' at (200, 300), size 60, left-aligned, in 'st' into g_new; returns the vertex count. */
static Uint32 draw_styled(const char *text, const FontStyle *st)
{
    renderer_begin_collect(&g_r, g_new, RENDERER_MAX_VERTICES);
    font_draw_styled(&g_r, text, vec2(200.0f, 300.0f), 60.0f, FONT_ALIGN_LEFT, st);
    Uint32 n = 0;
    (void)renderer_collected(&g_r, &n);
    return n;
}

static void test_the_plain_style_is_the_old_text(void)
{
    renderer_begin_collect(&g_r, g_old, RENDERER_MAX_VERTICES);
    font_draw_face_text(&g_r, VECFONT_READING, SCRIPT_LINE, vec2(200.0f, 300.0f), 60.0f, FONT_ALIGN_LEFT, ST_HIGH);
    Uint32 n_old = 0;
    (void)renderer_collected(&g_r, &n_old);
    const FontStyle plain = font_style(VECFONT_READING, ST_HIGH);
    const Uint32 n_new = draw_styled(SCRIPT_LINE, &plain);
    CHECK(n_old > 0 && n_old == n_new);
    CHECK(SDL_memcmp(g_old, g_new, n_old * sizeof(Vertex)) == 0);
    CHECK(near(font_styled_width(SCRIPT_LINE, 60.0f, &plain), vecfont_text_width(VECFONT_READING, SCRIPT_LINE, 60.0f)));
    CHECK(g_new[0].r == ST_HIGH.r * NEON_INTENSITY);   /* in the scene: a neon tube's brightness */
}

static void test_styles_change_what_they_say(void)
{
    const FontStyle plain = font_style(VECFONT_DISPLAY, ST_HIGH);
    const Uint32 n = draw_styled("HI", &plain);
    Vec2 lo, hi, lo2, hi2;
    CHECK(renderer_vertex_bounds(&g_r, 0, n, &lo, &hi));

    FontStyle st = plain;   /* weight: thicker strokes reach further out, the same strokes */
    st.weight = 2.0f;
    CHECK(draw_styled("HI", &st) == n);
    CHECK(renderer_vertex_bounds(&g_r, 0, n, &lo2, &hi2));
    CHECK(lo2.x < lo.x && hi2.x > hi.x && lo2.y < lo.y);

    st = plain;             /* slant: the top leans right, the baseline stays */
    st.slant = 0.25f;
    CHECK(draw_styled("I", &st) > 0);
    CHECK(renderer_vertex_bounds(&g_r, 0, RENDERER_MAX_VERTICES, &lo2, &hi2));
    (void)draw_styled("I", &plain);
    CHECK(renderer_vertex_bounds(&g_r, 0, RENDERER_MAX_VERTICES, &lo, &hi));
    CHECK(hi2.x > hi.x + 10.0f && fabsf(lo2.y - lo.y) < 3.0f);   /* a leaning stroke's square end tips a little */

    st = plain;             /* rotation: a quarter turn clockwise about 'pos' lays the upright "I" on its side, to the left of it */
    st.rotation = SDL_PI_F * 0.5f;
    CHECK(draw_styled("I", &st) > 0);
    CHECK(renderer_vertex_bounds(&g_r, 0, RENDERER_MAX_VERTICES, &lo2, &hi2));
    (void)draw_styled("I", &plain);
    CHECK(renderer_vertex_bounds(&g_r, 0, RENDERER_MAX_VERTICES, &lo, &hi));
    CHECK(fabsf((hi2.x - lo2.x) - (hi.y - lo.y)) < 4.0f);        /* its height is now its width ... */
    CHECK(fabsf((hi2.y - lo2.y) - (hi.x - lo.x)) < 4.0f);        /* ... and its width its height */
    CHECK(hi2.x < 200.0f + 10.0f && lo2.x < 200.0f - 40.0f);     /* the glyph hangs below 'pos', so it swings to its left */

    st = plain;             /* spacing: wider by one gap between two glyphs, in grid units */
    st.spacing = 3.0f;
    CHECK(near(font_styled_width("HI", 60.0f, &st), font_styled_width("HI", 60.0f, &plain) + 3.0f * vecfont_unit(60.0f)));
    CHECK(near(font_styled_width("H", 60.0f, &st), font_styled_width("H", 60.0f, &plain)));

    st = plain;             /* a shadow: the text twice, the dark copy first */
    st.shadow = (Color){ 0.0f, 0.0f, 0.0f, 0.5f };
    CHECK(draw_styled("HI", &st) == 2 * n);
    CHECK(g_new[0].r == 0.0f && g_new[0].a == 0.5f);
    CHECK(g_new[n].r == ST_HIGH.r * NEON_INTENSITY);

    st = plain;             /* round ends: three quads a stroke, of the CORNER kind */
    st.round = true;
    CHECK(draw_styled("HI", &st) == 3 * n);
    CHECK(renderer_run_kind(&g_r, 0) == RENDER_KIND_CORNER);

    st = plain;             /* glow: the brightness asked for */
    st.glow = 1.0f;
    (void)draw_styled("HI", &st);
    CHECK(g_new[0].r == ST_HIGH.r && g_new[0].g == ST_HIGH.g);
}

static void test_a_gradient_runs_top_to_baseline(void)
{
    FontStyle st = font_style(VECFONT_DISPLAY, ST_HIGH);
    st.color_low = ST_LOW;
    st.glow = 1.0f;
    const Uint32 n = draw_styled("I", &st);
    CHECK(n > 6);   /* its upright is cut into pieces */
    float g_top = 0.0f, g_bottom = 0.0f, y_top = 1e9f, y_bottom = -1e9f;
    for (Uint32 i = 0; i < n; i++) {
        CHECK(g_new[i].g <= ST_HIGH.g + 1e-5f && g_new[i].g >= ST_LOW.g - 1e-5f);
        if (g_new[i].y < y_top) { y_top = g_new[i].y; g_top = g_new[i].g; }
        if (g_new[i].y > y_bottom) { y_bottom = g_new[i].y; g_bottom = g_new[i].g; }
    }
    CHECK(g_top > g_bottom + 0.2f);   /* nearer the high colour at the top, the low one at the baseline */
}

static void test_no_neon_brightness_in_an_interface_layer(void)
{
    renderer_begin_collect(&g_r, g_new, RENDERER_MAX_VERTICES);
    renderer_set_layer(&g_r, RENDER_LAYER_UI);
    font_draw_text(&g_r, "HI", vec2(200.0f, 300.0f), 60.0f, FONT_ALIGN_LEFT, ST_HIGH);
    CHECK(renderer_stats(&g_r).vertices > 0);
    CHECK(g_new[0].r == ST_HIGH.r && g_new[0].g == ST_HIGH.g && g_new[0].b == ST_HIGH.b);
}

int main(void)
{
    test_the_plain_style_is_the_old_text();
    test_styles_change_what_they_say();
    test_a_gradient_runs_top_to_baseline();
    test_no_neon_brightness_in_an_interface_layer();
    test_every_glyph_has_strokes_inside_its_box();
    test_space_and_control_characters();
    test_glyph_strokes_respects_max();
    test_chain_tokens();
    test_descenders_reach_below_the_baseline();
    test_round_is_proportional_with_a_lower_case();
    test_round_reads_quarter_units();
    test_round_rings_are_chains_of_short_chords();
    test_display_widths_are_the_old_font_widths();
    test_widths_add_up();
    test_wrap_breaks_at_spaces();
    test_wrap_hard_breaks_a_long_word();
    test_wrap_honours_newlines();
    test_wrap_respects_max_lines();
    test_wrap_empty_string();
    test_drawable();
    test_capitals_draw_as_before();
    test_drawing_every_character();
    return test_finish();
}
