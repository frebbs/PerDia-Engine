/* =============================================================================
 * tests/test_sdffont.c: the real font (render/sdffont.h, render/sdffont_baked.h)
 *
 * The baked data, as the build made it: both faces have every glyph, each
 * box inside its atlas with the field's spread round it, an edge somewhere
 * in every picture, "far outside" at every box's rim, and the kerning pairs
 * in the order the binary search needs.
 *
 * The pure half, headless: UTF-8 decodes (and a bad byte is one '?');
 * widths are positive and grow in step with the size; a kerned pair is
 * narrower than its two letters apart; tabular digits all advance alike and
 * a number keeps its width whatever its digits; the line measures; layout
 * gives one quad for each character with a picture, honours the caller's
 * maximum, aligns, and puts the capitals between pos.y and pos.y + size.
 *
 * The drawing half, into a renderer that only collects vertices (no window,
 * no GPU), with a font of test textures: six vertices for each quad of the
 * layout, at the layout's places, in one draw run that uses the face's
 * atlas; nothing drawn without a font; a string longer than the drawing's
 * inner batch is drawn whole.
 *
 * (That a second bake gives the same bytes is the engine.bake_font test.)
 * ============================================================================= */

#include "test_common.h"

#include <math.h>
#include <SDL3/SDL.h>
#include "render/font.h"
#include "render/renderer.h"
#include "render/sdffont.h"
#include "render/sdffont_baked.h"

static const SdfFace FACES[SDFFONT_FACE_COUNT] = {SDFFONT_REGULAR, SDFFONT_SEMIBOLD};
static const SdfBakedFace *const BAKED[SDFFONT_FACE_COUNT] = {&sdffont_baked_regular, &sdffont_baked_semibold};

/* True if a and b differ by less than a ten-thousandth of their size. */
static bool near(float a, float b)
{
    return fabsf(a - b) <= 1e-4f * (1.0f + fabsf(a) + fabsf(b));
}

/* ---- The baked data ---------------------------------------------------- */

/* The highest byte in a glyph's box, and the highest on the box's rim. */
static void box_peaks(const SdfBakedFace *b, const SdfBakedGlyph *g, int *inside, int *rim)
{
    *inside = *rim = 0;
    for (int y = 0; y < g->h; y++) {
        for (int x = 0; x < g->w; x++) {
            const int d = b->atlas[(g->y + y) * b->atlas_width + g->x + x];
            *inside = SDL_max(*inside, d);
            if (x == 0 || y == 0 || x == g->w - 1 || y == g->h - 1) {
                *rim = SDL_max(*rim, d);
            }
        }
    }
}

static void test_baked_faces_are_well_formed(void)
{
    for (int f = 0; f < SDFFONT_FACE_COUNT; f++) {
        const SdfBakedFace *b = BAKED[f];
        REQUIRE(b->atlas != NULL && b->glyphs != NULL && b->kerns != NULL);
        CHECK(b->glyph_count == SDFFONT_BAKED_GLYPHS);
        CHECK(b->atlas_width > 0 && b->atlas_height > 0 && b->em_texels > 0 && b->spread_texels > 0);
        CHECK(b->units_per_em > 0 && b->cap_height > 0 && b->cap_height < b->ascent && b->descent > 0);
        for (int i = 0; i < b->glyph_count; i++) {
            const SdfBakedGlyph *g = &b->glyphs[i];
            if (g->w == 0) {
                continue;   /* a space: no picture */
            }
            CHECK(g->x + g->w <= b->atlas_width && g->y + g->h <= b->atlas_height);
            CHECK(g->w > 2 * b->spread_texels && g->h > 2 * b->spread_texels);
            int inside = 0, rim = 0;
            box_peaks(b, g, &inside, &rim);
            /* Something of the letter is inside its outline; the rim is the
             * spread away from it, so nearly "far outside" (well below the edge). */
            if (inside < b->edge || rim > b->edge / 4) {
                fprintf(stderr, "  face %d glyph %d: peak %d, rim %d\n", f, i, inside, rim);
            }
            CHECK(inside >= b->edge);
            CHECK(rim <= b->edge / 4);
        }
        /* The letters and digits have pictures; the two spaces have none. */
        CHECK(b->glyphs[sdffont_baked_index('A')].w > 0 && b->glyphs[sdffont_baked_index('0')].w > 0);
        CHECK(b->glyphs[sdffont_baked_index(0xE9)].w > 0);   /* e acute */
        CHECK(b->glyphs[sdffont_baked_index(' ')].w == 0 && b->glyphs[sdffont_baked_index(' ')].advance > 0);
        CHECK(b->glyphs[sdffont_baked_index(0xA0)].w == 0);  /* the no-break space */
    }
}

static void test_baked_kerning_is_sorted(void)
{
    for (int f = 0; f < SDFFONT_FACE_COUNT; f++) {
        const SdfBakedFace *b = BAKED[f];
        CHECK(b->kern_count > 100);   /* Inter kerns thousands of pairs of this set */
        int before = -1;
        for (int i = 0; i < b->kern_count; i++) {
            const int key = b->kerns[i].left * 65536 + b->kerns[i].right;
            CHECK(key > before);   /* strictly rising: sorted, and no pair twice */
            CHECK(b->kerns[i].left < b->glyph_count && b->kerns[i].right < b->glyph_count && b->kerns[i].adjust != 0);
            before = key;
        }
    }
}

static void test_baked_index(void)
{
    CHECK(sdffont_baked_index(32) == 0 && sdffont_baked_index(126) == 94);
    CHECK(sdffont_baked_index(160) == 95 && sdffont_baked_index(255) == SDFFONT_BAKED_BASIC - 1);
    /* The extras: found in their sorted order, and every number goes back to its code point. */
    CHECK(sdffont_baked_index(0x0127) == SDFFONT_BAKED_BASIC && sdffont_baked_index(0x2265) == SDFFONT_BAKED_GLYPHS - 1);
    CHECK(sdffont_baked_index(0x03C0) > SDFFONT_BAKED_BASIC && sdffont_baked_index(0x03A2) == -1);
    for (int i = 0; i < SDFFONT_BAKED_GLYPHS; i++) CHECK(sdffont_baked_index(sdffont_baked_codepoint(i)) == i);
    for (int i = 1; i < SDFFONT_BAKED_EXTRAS; i++) CHECK(SDFFONT_BAKED_EXTRA[i - 1] < SDFFONT_BAKED_EXTRA[i]);
    CHECK(sdffont_baked_codepoint(-1) == -1 && sdffont_baked_codepoint(SDFFONT_BAKED_GLYPHS) == -1);
    CHECK(sdffont_baked_index(31) == -1 && sdffont_baked_index(127) == -1 && sdffont_baked_index(159) == -1);
    CHECK(sdffont_baked_index(256) == -1 && sdffont_baked_index(0x20AC) == -1 && sdffont_baked_index(-5) == -1);
}

/* ---- UTF-8 -------------------------------------------------------------- */

static void test_utf8_decodes(void)
{
    const char *s = "A\xC3\xA9\xE2\x82\xAC\xF0\x9F\x98\x80z";   /* A, e acute, the euro sign, an emoji, z */
    CHECK(sdffont_utf8_next(&s) == 'A');
    CHECK(sdffont_utf8_next(&s) == 0xE9);
    CHECK(sdffont_utf8_next(&s) == 0x20AC);
    CHECK(sdffont_utf8_next(&s) == 0x1F600);
    CHECK(sdffont_utf8_next(&s) == 'z');
    const char *end = s;
    CHECK(sdffont_utf8_next(&s) == 0 && s == end);   /* at the '\0': 0, and it stays there */
    CHECK(sdffont_utf8_next(&s) == 0 && s == end);
}

/* True if 'text' decodes to the 'count' characters of 'want', in order.
 * (One call a character, in a loop: written as a && b && c of the same call,
 * clang-tidy reads the comparisons as the same expression and calls it always false.) */
static bool decodes_to(const char *text, const int *want, int count)
{
    for (int i = 0; i < count; i++) {
        if (sdffont_utf8_next(&text) != want[i]) return false;
    }
    return true;
}

static void test_utf8_bad_bytes_are_question_marks(void)
{
    /* Each bad byte is ONE '?', and the good characters after it still decode. */
    CHECK(decodes_to("\xA9k", (const int[]){ '?', 'k', 0 }, 3));            /* a continuation byte with no lead */
    CHECK(decodes_to("\xC3", (const int[]){ '?', 0 }, 2));                  /* a lead byte, then the end */
    CHECK(decodes_to("\xE2\x82k", (const int[]){ '?', '?', 'k' }, 3));      /* three bytes promised, two given */
    CHECK(decodes_to("\xC0\xAF", (const int[]){ '?', '?', 0 }, 3));         /* '/' written in two bytes: refused */
    CHECK(decodes_to("\xED\xA0\x80", (const int[]){ '?' }, 1));            /* U+D800: half of a UTF-16 pair */
    CHECK(decodes_to("\xFF", (const int[]){ '?', 0 }, 2));                  /* never a UTF-8 byte */
}

/* ---- Measuring ---------------------------------------------------------- */

static void test_widths_are_positive_and_scale_with_size(void)
{
    for (int f = 0; f < SDFFONT_FACE_COUNT; f++) {
        const SdfFace face = FACES[f];
        CHECK(sdffont_text_width(face, "", 24.0f, 0) == 0.0f);
        CHECK(sdffont_text_width(face, NULL, 24.0f, 0) == 0.0f);
        for (int ch = 32; ch <= 126; ch++) {
            const char one[2] = {(char)ch, '\0'};
            CHECK(sdffont_text_width(face, one, 24.0f, 0) > 0.0f);
        }
        const char *text = "Speed 1,204 m/s (relative)";
        const float w = sdffont_text_width(face, text, 24.0f, 0);
        CHECK(w > 0.0f);
        CHECK(near(sdffont_text_width(face, text, 48.0f, 0), 2.0f * w));
        CHECK(near(sdffont_text_width(face, text, 8.0f, 0), w / 3.0f));
        /* Control characters take no room. */
        CHECK(near(sdffont_text_width(face, "ab\ncd\t", 24.0f, 0), sdffont_text_width(face, "abcd", 24.0f, 0)));
    }
    /* The semibold face is the wider of the two. */
    CHECK(sdffont_text_width(SDFFONT_SEMIBOLD, "Navigation", 24.0f, 0) > sdffont_text_width(SDFFONT_REGULAR, "Navigation", 24.0f, 0));
}

static void test_kerning_narrows_a_pair(void)
{
    for (int f = 0; f < SDFFONT_FACE_COUNT; f++) {
        const SdfFace face = FACES[f];
        const float a = sdffont_text_width(face, "A", 40.0f, 0);
        const float v = sdffont_text_width(face, "V", 40.0f, 0);
        CHECK(sdffont_text_width(face, "AV", 40.0f, 0) < a + v - 0.5f);   /* closer by a good part of a unit */
        /* A pair the font leaves alone adds up exactly. */
        const float h = sdffont_text_width(face, "H", 40.0f, 0);
        CHECK(near(sdffont_text_width(face, "HH", 40.0f, 0), 2.0f * h));
    }
}

static void test_latin1_and_missing_characters(void)
{
    const SdfFace face = SDFFONT_REGULAR;
    /* "é" in UTF-8 is one character, about as wide as an 'e', not two '?'. */
    const float e = sdffont_text_width(face, "e", 30.0f, 0);
    const float q = sdffont_text_width(face, "?", 30.0f, 0);
    CHECK(near(sdffont_text_width(face, "\xC3\xA9", 30.0f, 0), e));
    /* A character past Latin-1 (the euro sign, three bytes) is ONE '?'; so is a bad byte. */
    CHECK(near(sdffont_text_width(face, "\xE2\x82\xAC", 30.0f, 0), q));
    CHECK(near(sdffont_text_width(face, "\xFF", 30.0f, 0), q));
    SdfQuad quads[4];
    CHECK(sdffont_layout(face, "\xC3\xA9\xC3\x9F\xC2\xB0", vec2(0.0f, 0.0f), 30.0f, FONT_ALIGN_LEFT, 0, quads, 4) == 3);
    /* The accent stands above the x-height: the e acute's box starts higher than the e's. */
    SdfQuad plain;
    CHECK(sdffont_layout(face, "e", vec2(0.0f, 0.0f), 30.0f, FONT_ALIGN_LEFT, 0, &plain, 1) == 1);
    CHECK(quads[0].y0 < plain.y0);
}

static void test_tabular_digits(void)
{
    for (int f = 0; f < SDFFONT_FACE_COUNT; f++) {
        const SdfFace face = FACES[f];
        const float one = sdffont_text_width(face, "1", 32.0f, 0);
        const float zero = sdffont_text_width(face, "0", 32.0f, 0);
        CHECK(one < zero);   /* why tabular figures are needed: plain digits differ */
        const float column = sdffont_text_width(face, "0", 32.0f, SDFFONT_TABULAR);
        for (int d = '0'; d <= '9'; d++) {
            const char digit[2] = {(char)d, '\0'};
            CHECK(near(sdffont_text_width(face, digit, 32.0f, SDFFONT_TABULAR), column));
            CHECK(sdffont_text_width(face, digit, 32.0f, 0) <= column + 1e-3f);   /* the column is the widest digit */
        }
        /* A number keeps its width whatever its digits, and the letters after it their place. */
        const float w = sdffont_text_width(face, "1111.11 km", 32.0f, SDFFONT_TABULAR);
        CHECK(near(sdffont_text_width(face, "7049.38 km", 32.0f, SDFFONT_TABULAR), w));
        CHECK(!near(sdffont_text_width(face, "7049.38 km", 32.0f, 0), sdffont_text_width(face, "1111.11 km", 32.0f, 0)));
        /* Each digit is centred in its column: the 1's box sits further in than it does untabulated. */
        SdfQuad plain, tab;
        CHECK(sdffont_layout(face, "1", vec2(0.0f, 0.0f), 32.0f, FONT_ALIGN_LEFT, 0, &plain, 1) == 1);
        CHECK(sdffont_layout(face, "1", vec2(0.0f, 0.0f), 32.0f, FONT_ALIGN_LEFT, SDFFONT_TABULAR, &tab, 1) == 1);
        CHECK(near(tab.x0 - plain.x0, (column - one) * 0.5f));
        /* Text with no digit is the same either way. */
        CHECK(near(sdffont_text_width(face, "AVATAR", 32.0f, SDFFONT_TABULAR), sdffont_text_width(face, "AVATAR", 32.0f, 0)));
    }
}

static void test_line_metrics(void)
{
    for (int f = 0; f < SDFFONT_FACE_COUNT; f++) {
        const SdfLineMetrics m = sdffont_line_metrics(FACES[f], 30.0f);
        CHECK(near(m.cap_height, 30.0f));
        CHECK(m.em > m.cap_height && m.ascent > m.cap_height && m.descent > 0.0f && m.line_gap >= 0.0f);
        CHECK(near(m.line_height, m.ascent + m.descent + m.line_gap));
        CHECK(m.line_height > m.cap_height * 1.3f && m.line_height < m.cap_height * 2.2f);
        const SdfLineMetrics twice = sdffont_line_metrics(FACES[f], 60.0f);
        CHECK(near(twice.line_height, 2.0f * m.line_height) && near(twice.em, 2.0f * m.em));
        CHECK(sdffont_field_range(FACES[f], 30.0f) > 0.0f);
        CHECK(near(sdffont_field_range(FACES[f], 60.0f), 2.0f * sdffont_field_range(FACES[f], 30.0f)));
    }
}

/* ---- Layout -------------------------------------------------------------- */

static void test_layout_counts_and_respects_max(void)
{
    SdfQuad quads[32];
    const Vec2 at = vec2(100.0f, 200.0f);
    /* Eleven characters, one a space, one a newline: nine pictures. */
    CHECK(sdffont_layout(SDFFONT_REGULAR, "Hello\nWor d", at, 20.0f, FONT_ALIGN_LEFT, 0, quads, 32) == 9);
    CHECK(sdffont_layout(SDFFONT_REGULAR, "", at, 20.0f, FONT_ALIGN_LEFT, 0, quads, 32) == 0);
    CHECK(sdffont_layout(SDFFONT_REGULAR, NULL, at, 20.0f, FONT_ALIGN_LEFT, 0, quads, 32) == 0);
    CHECK(sdffont_layout(SDFFONT_REGULAR, "   ", at, 20.0f, FONT_ALIGN_LEFT, 0, quads, 32) == 0);
    /* Past the maximum nothing is written, and the whole count still comes back. */
    for (int i = 0; i < 32; i++) {
        quads[i].x0 = -7.0f;
    }
    CHECK(sdffont_layout(SDFFONT_REGULAR, "ABCDEF", at, 20.0f, FONT_ALIGN_LEFT, 0, quads, 2) == 6);
    CHECK(quads[1].x0 != -7.0f && quads[2].x0 == -7.0f);
    CHECK(sdffont_layout(SDFFONT_REGULAR, "ABCDEF", at, 20.0f, FONT_ALIGN_LEFT, 0, NULL, 0) == 6);
}

static void test_layout_places_the_capitals(void)
{
    for (int f = 0; f < SDFFONT_FACE_COUNT; f++) {
        const SdfBakedFace *b = BAKED[f];
        const float size = 40.0f;
        const Vec2 at = vec2(100.0f, 200.0f);
        SdfQuad quads[8];
        REQUIRE(sdffont_layout(FACES[f], "HEg", at, size, FONT_ALIGN_LEFT, 0, quads, 8) == 3);
        /* A box is the letter and the field's spread round it. Taking the
         * spread off, a flat capital stands from pos.y to pos.y + size,
         * within a texel's rounding (the bake places boxes on whole texels). */
        const float texel = sdffont_line_metrics(FACES[f], size).em / (float)b->em_texels;
        const float spread = (float)b->spread_texels * texel;
        CHECK(fabsf((quads[0].y0 + spread) - at.y) <= texel);
        CHECK(fabsf((quads[0].y1 - spread) - (at.y + size)) <= texel);
        CHECK(quads[2].y1 - spread > at.y + size + size * 0.15f);   /* the g hangs below the baseline */
        /* Left to right, each box inside the atlas's 0..1. */
        CHECK(quads[0].x0 < quads[1].x0 && quads[1].x0 < quads[2].x0);
        for (int i = 0; i < 3; i++) {
            CHECK(quads[i].x1 > quads[i].x0 && quads[i].y1 > quads[i].y0);
            CHECK(quads[i].u0 >= 0.0f && quads[i].u1 <= 1.0f && quads[i].u1 > quads[i].u0);
            CHECK(quads[i].v0 >= 0.0f && quads[i].v1 <= 1.0f && quads[i].v1 > quads[i].v0);
        }
        /* The first letter starts at pos.x: its outline a few texels in (its own side bearing), never left of it. */
        CHECK(quads[0].x0 + spread >= at.x && quads[0].x0 + spread <= at.x + 8.0f * texel);
    }
}

static void test_layout_aligns(void)
{
    const char *text = "Orbit 42";
    const float size = 28.0f;
    const float width = sdffont_text_width(SDFFONT_SEMIBOLD, text, size, 0);
    SdfQuad left[8], centre[8], right[8];
    const Vec2 at = vec2(500.0f, 50.0f);
    REQUIRE(sdffont_layout(SDFFONT_SEMIBOLD, text, at, size, FONT_ALIGN_LEFT, 0, left, 8) == 7);
    REQUIRE(sdffont_layout(SDFFONT_SEMIBOLD, text, at, size, FONT_ALIGN_CENTER, 0, centre, 8) == 7);
    REQUIRE(sdffont_layout(SDFFONT_SEMIBOLD, text, at, size, FONT_ALIGN_RIGHT, 0, right, 8) == 7);
    for (int i = 0; i < 7; i++) {
        CHECK(near(left[i].x0 - centre[i].x0, width * 0.5f));
        CHECK(near(left[i].x0 - right[i].x0, width));
        CHECK(near(left[i].y0, right[i].y0) && near(left[i].u0, right[i].u0));
    }
}

/* ---- Drawing -------------------------------------------------------------- */

static Renderer g_r;                 /* static: a Renderer is big */
static Vertex   g_vertices[8192];

static void test_drawing_matches_the_layout(void)
{
    SdfFont font;
    sdffont_test_init(&font);
    CHECK(sdffont_ready(&font, SDFFONT_REGULAR) && sdffont_ready(&font, SDFFONT_SEMIBOLD));
    CHECK(font.atlas[SDFFONT_REGULAR].gpu_texture != font.atlas[SDFFONT_SEMIBOLD].gpu_texture);
    const Color c = { 0.9f, 0.95f, 1.0f, 1.0f };
    const char *text = "Caf\xC3\xA9 12.5 \xC2\xB0""C";
    const Vec2 at = vec2(640.0f, 300.0f);
    for (int f = 0; f < SDFFONT_FACE_COUNT; f++) {
        SdfQuad quads[32];
        const int n = sdffont_layout(FACES[f], text, at, 36.0f, FONT_ALIGN_CENTER, SDFFONT_TABULAR, quads, 32);
        REQUIRE(n == 10);
        renderer_begin_collect(&g_r, g_vertices, SDL_arraysize(g_vertices));
        sdffont_draw_text(&g_r, &font, FACES[f], text, at, 36.0f, FONT_ALIGN_CENTER, SDFFONT_TABULAR, c);
        Uint32 count = 0;
        const Vertex *v = renderer_collected(&g_r, &count);
        REQUIRE(v != NULL && count == (Uint32)n * 6);   /* two triangles a quad */
        CHECK(renderer_stats(&g_r).runs == 1);
        CHECK(renderer_run_uses(&g_r, 0, &font.atlas[f]));
        for (int i = 0; i < n; i++) {
            Vec2 lo, hi;
            REQUIRE(renderer_vertex_bounds(&g_r, (Uint32)i * 6, 6, &lo, &hi));
            CHECK(near(lo.x, quads[i].x0) && near(lo.y, quads[i].y0) && near(hi.x, quads[i].x1) && near(hi.y, quads[i].y1));
            /* The first vertex of a quad is its top-left corner, with the atlas's corner and the colour. */
            const Vertex *tl = &v[i * 6];
            CHECK(near(tl->u, quads[i].u0) && near(tl->v, quads[i].v0));
            CHECK(tl->r == c.r && tl->g == c.g && tl->b == c.b && tl->a == c.a);
        }
    }
}

static void test_drawing_without_a_font_draws_nothing(void)
{
    const Color c = { 1.0f, 1.0f, 1.0f, 1.0f };
    SdfFont none;
    SDL_zero(none);   /* every byte 0: as before sdffont_gpu_init, or after it failed */
    Uint32 count = 99;
    renderer_begin_collect(&g_r, g_vertices, SDL_arraysize(g_vertices));
    sdffont_draw_text(&g_r, &none, SDFFONT_REGULAR, "nothing", vec2(0.0f, 0.0f), 20.0f, FONT_ALIGN_LEFT, 0, c);
    sdffont_draw_text(&g_r, NULL, SDFFONT_REGULAR, "nothing", vec2(0.0f, 0.0f), 20.0f, FONT_ALIGN_LEFT, 0, c);
    SdfFont font;
    sdffont_test_init(&font);
    sdffont_draw_text(&g_r, &font, SDFFONT_REGULAR, NULL, vec2(0.0f, 0.0f), 20.0f, FONT_ALIGN_LEFT, 0, c);
    sdffont_draw_text(&g_r, &font, SDFFONT_REGULAR, "", vec2(0.0f, 0.0f), 20.0f, FONT_ALIGN_LEFT, 0, c);
    (void)renderer_collected(&g_r, &count);
    CHECK(count == 0);
    CHECK(!sdffont_ready(&none, SDFFONT_REGULAR) && !sdffont_ready(NULL, SDFFONT_REGULAR));
    CHECK(!sdffont_ready(&font, SDFFONT_FACE_COUNT));
}

static void test_drawing_a_long_string(void)
{
    /* 200 letters: more than the drawing's inner batch of quads, so it is pushed in several goes. */
    char text[201];
    for (int i = 0; i < 200; i++) {
        text[i] = (char)('a' + i % 26);
    }
    text[200] = '\0';
    SdfFont font;
    sdffont_test_init(&font);
    const Color c = { 1.0f, 1.0f, 1.0f, 1.0f };
    renderer_begin_collect(&g_r, g_vertices, SDL_arraysize(g_vertices));
    sdffont_draw_text(&g_r, &font, SDFFONT_REGULAR, text, vec2(10.0f, 10.0f), 12.0f, FONT_ALIGN_LEFT, 0, c);
    Uint32 count = 0;
    (void)renderer_collected(&g_r, &count);
    CHECK(count == 200 * 6);
    CHECK(renderer_stats(&g_r).runs == 1);
    /* The picture ends where the measured width says, give or take the last letter's box. */
    Vec2 lo, hi;
    REQUIRE(renderer_vertex_bounds(&g_r, 0, count, &lo, &hi));
    const float width = sdffont_text_width(SDFFONT_REGULAR, text, 12.0f, 0);
    CHECK(fabsf((hi.x - 10.0f) - width) < 12.0f);
}

int main(void)
{
    test_baked_faces_are_well_formed();
    test_baked_kerning_is_sorted();
    test_baked_index();
    test_utf8_decodes();
    test_utf8_bad_bytes_are_question_marks();
    test_widths_are_positive_and_scale_with_size();
    test_kerning_narrows_a_pair();
    test_latin1_and_missing_characters();
    test_tabular_digits();
    test_line_metrics();
    test_layout_counts_and_respects_max();
    test_layout_places_the_capitals();
    test_layout_aligns();
    test_drawing_matches_the_layout();
    test_drawing_without_a_font_draws_nothing();
    test_drawing_a_long_string();
    return test_finish();
}
