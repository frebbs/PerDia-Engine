/* =============================================================================
 * tests/test_ui_screen.c: the interface's screens: a style from text, a
 * wrapped paragraph, pins on the world, the options screen, and all of it
 * without a pointer. No window and no GPU.
 *
 * Drawing is read back from the renderer's COLLECTING mode
 * (render/renderer.h); interaction is driven by UiInput values made by
 * hand, one a tick, as tests/test_ui.c does. What is checked:
 *   - A STYLE AS TEXT (ui_style_parse, _load, _write): every refusal names
 *     its line and leaves the style untouched; the two files the engine
 *     ships give the two built-in styles byte for byte; a written style
 *     reads back the same;
 *   - THE REAL FONT'S WRAP (sdffont_wrap) by its rules, and ui_paragraph
 *     laid out the same in both kinds of pass;
 *   - PINS (ui_pin, ui_pin_button): on the point, kept in the picture at
 *     its edges, an arrow for a point behind the camera, chosen by the
 *     pointer and by the keys;
 *   - THE SCREEN (ui/ui_screen.h) driven as a GAMEPAD would, with no
 *     pointer at all: opened, a page turned, the focus walked, a slider
 *     and a switch changed, shut with back; and a tab clicked;
 *   - the two input adapters' new field (tab).
 *
 * The names start with ust_ (UST_): test_common.h brings in a game's
 * headers, whose names must not clash.
 * ============================================================================= */

#include "test_common.h"

#include <SDL3/SDL.h>
#include "core/host.h"
#include "input/input.h"
#include "render/renderer.h"
#include "render/renderer_patch.h"
#include "render/sdffont.h"
#include "render/uiview.h"
#include "ui/ui.h"
#include "ui/ui_screen.h"

/* Big things are static: a Renderer and a vertex array do not belong on the stack. */
static Renderer g_ust_r;
static Vertex   g_ust_batch[RENDERER_MAX_VERTICES];

static const float UST_DT = 1.0f / 60.0f;

/* ---- A style as text ---------------------------------------------------------- */

/* 'text' must be refused with an error starting 'want', and leave the style alone. */
static void ust_refused(const char *text, const char *want)
{
    UiStyle style = ui_style_clean();
    const UiStyle before = style;
    char error[96] = "untouched";
    CHECK(!ui_style_parse(&style, text, error, sizeof error));
    CHECK(SDL_strncmp(error, want, SDL_strlen(want)) == 0);
    if (SDL_strncmp(error, want, SDL_strlen(want)) != 0) fprintf(stderr, "  got \"%s\", wanted \"%s...\"\n", error, want);
    CHECK(same_bytes(&style, &before, sizeof style));   /* nothing half-applied */
}

static void test_style_refusals(void)
{
    ust_refused("colour = #ffffff\n", "line 1: unknown name 'colour'");
    ust_refused("# a comment\n\naccent = #4fd8ff\ntext_body = big\n", "line 4: bad value 'big'");
    ust_refused("accent = #4fd8ff\npadding = 4\naccent = #000000\n", "line 3: repeated name 'accent'");
    ust_refused("text_body = 20\nbase = neon\n", "line 2: not the first line: 'base'");
    ust_refused("base = shiny\n", "line 1: unknown base 'shiny'");
    ust_refused("padding 12\n", "line 1: no '=' in");
    ust_refused("padding =   \n", "line 1: no value for 'padding'");
    ust_refused("row_gap = 4 # fine\npadding =   # a colour, not a comment\n", "line 2: bad value '# a colour");
    ust_refused("accent = #12345\n", "line 1: bad value");            /* five digits */
    ust_refused("accent = #12345g\n", "line 1: bad value");           /* not hexadecimal */
    ust_refused("accent = 0.1 0.2\n", "line 1: bad value");           /* two numbers */
    ust_refused("accent = 0.1 0.2 0.3 1.5\n", "line 1: bad value");   /* alpha above 1 */
    ust_refused("panel_opacity = 1.5\n", "line 1: bad value");        /* out of range */
    ust_refused("text_body = 20 30\n", "line 1: bad value");          /* one number wanted */
    ust_refused("face = comic\n", "line 1: bad value 'comic'");
    ust_refused("in_scene = maybe\n", "line 1: bad value 'maybe'");
    ust_refused("padding = 3\r\nrow_gap = -1\r\n", "line 2: bad value '-1'");   /* a Windows file: the same line numbers */
    /* The line number counts every line, comments and empty ones too. */
    ust_refused("# one\n# two\n\n\n\n\nface = real\nnope = 1\n", "line 8: unknown name 'nope'");
    /* No error array is fine too. */
    UiStyle style = ui_style_neon();
    CHECK(!ui_style_parse(&style, "nope = 1", NULL, 0));
}

static void test_style_values(void)
{
    UiStyle style = ui_style_neon();
    char error[96];
    const char *text =
        "base = clean   # start again from the clean look\n"
        "face       = real_bold\n"
        "accent     = #4fd8ff          # six digits: alpha 1\n"
        "panel      = #05080d80\n"
        "warn       = 0.25 0.5 1.0\n"
        "\tfocus = 2 0.5 0.25 0.75\n"
        "text_body  = 20\n"
        "in_scene   = yes";            /* no newline at the end */
    CHECK(ui_style_parse(&style, text, error, sizeof error) && error[0] == '\0');
    const UiStyle clean = ui_style_clean();
    CHECK(style.face == UI_FACE_REAL_BOLD && style.text_body == 20.0f && style.in_scene);
    CHECK(style.accent.r == (float)0x4f / 255.0f && style.accent.g == (float)0xd8 / 255.0f && style.accent.b == 1.0f && style.accent.a == 1.0f);
    CHECK(style.panel.b == (float)0x0d / 255.0f && style.panel.a == (float)0x80 / 255.0f);
    CHECK(style.warn.r == 0.25f && style.warn.g == 0.5f && style.warn.b == 1.0f && style.warn.a == 1.0f);
    CHECK(style.focus.r == 2.0f && style.focus.a == 0.75f);   /* brighter than white is allowed: it blooms */
    /* What was not named is the base's. */
    CHECK(style.text_small == clean.text_small && style.panel_radius == clean.panel_radius && style.dim.g == clean.dim.g);
    /* Without 'base' the lines go on top of the style handed in. */
    UiStyle neon = ui_style_neon();
    CHECK(ui_style_parse(&neon, "row_gap = 9\n", NULL, 0) && neon.row_gap == 9.0f && neon.face == UI_FACE_VECTOR_DISPLAY);
    /* Empty text and NULL change nothing and succeed. */
    const UiStyle before = neon;
    CHECK(ui_style_parse(&neon, "", NULL, 0) && ui_style_parse(&neon, NULL, NULL, 0) && same_bytes(&neon, &before, sizeof neon));
}

/* The files the engine ships are the built-in styles, exactly; and
 * a style written out reads back to the same bytes. */
static void test_style_files(void)
{
    char error[160];
    /* Each file is read on top of the OTHER style: it must name every field. */
    UiStyle neon = ui_style_clean(), clean = ui_style_neon();
    const UiStyle want_neon = ui_style_neon(), want_clean = ui_style_clean();
    CHECK(ui_style_load(&neon, PERDIA_STYLES_DIR "/neon.style", error, sizeof error));
    if (error[0] != '\0') fprintf(stderr, "  neon.style: %s\n", error);
    CHECK(same_bytes(&neon, &want_neon, sizeof neon));
    CHECK(ui_style_load(&clean, PERDIA_STYLES_DIR "/clean.style", error, sizeof error));
    if (error[0] != '\0') fprintf(stderr, "  clean.style: %s\n", error);
    CHECK(same_bytes(&clean, &want_clean, sizeof clean));

    /* The third shipped look starts from the clean one ('base') and takes the vector font's round face. */
    UiStyle round = ui_style_neon();
    CHECK(ui_style_load(&round, PERDIA_STYLES_DIR "/round.style", error, sizeof error));
    if (error[0] != '\0') fprintf(stderr, "  round.style: %s\n", error);
    CHECK(round.face == UI_FACE_VECTOR_ROUND && !round.in_scene && round.large_scale == want_clean.large_scale);

    /* The default look starts from the clean one too, and reads back to ui_style_holo exactly. */
    UiStyle holo = ui_style_neon();
    const UiStyle want_holo = ui_style_holo();
    CHECK(ui_style_load(&holo, PERDIA_STYLES_DIR "/holo.style", error, sizeof error));
    if (error[0] != '\0') fprintf(stderr, "  holo.style: %s\n", error);
    CHECK(same_bytes(&holo, &want_holo, sizeof holo));

    /* A file that is not there: refused, with words, and the style kept. */
    UiStyle kept = ui_style_neon();
    CHECK(!ui_style_load(&kept, PERDIA_STYLES_DIR "/no_such.style", error, sizeof error));
    CHECK(SDL_strncmp(error, "cannot read", 11) == 0 && same_bytes(&kept, &want_neon, sizeof kept));

    /* The round trip, for both and for one with odd numbers. */
    UiStyle odd = ui_style_clean();
    odd.accent = (Color){ 1.0f / 3.0f, 0.1f, 2.0f / 7.0f, 0.123456789f };
    odd.padding = 17.3f;
    odd.face = UI_FACE_VECTOR_READING;
    const UiStyle styles[3] = { want_neon, want_clean, odd };
    for (int i = 0; i < 3; i++) {
        char text[2048];
        const size_t length = ui_style_write(&styles[i], text, sizeof text);
        CHECK(length > 0 && length < sizeof text && SDL_strlen(text) == length);
        UiStyle back = i == 0 ? ui_style_clean() : ui_style_neon();
        CHECK(ui_style_parse(&back, text, error, sizeof error) && same_bytes(&back, &styles[i], sizeof back));
        /* Too small an array: cut short and still a string; the length is the whole text's. */
        char small[40];
        CHECK(ui_style_write(&styles[i], small, sizeof small) == length && SDL_strlen(small) < sizeof small);
        CHECK(ui_style_write(&styles[i], NULL, 0) == length);
    }
}

/* ---- The real font's wrap ----------------------------------------------------- */

/* Is line 'i' of 'text' exactly 'want'? */
static bool ust_line_is(const char *text, const SdfSpan *lines, int i, const char *want)
{
    return (size_t)lines[i].length == SDL_strlen(want) && SDL_strncmp(text + lines[i].start, want, (size_t)lines[i].length) == 0;
}

static void test_wrap(void)
{
    SdfSpan lines[16];
    const float size = 20.0f;
    CHECK(sdffont_wrap(SDFFONT_REGULAR, NULL, size, 100.0f, 0, lines, 16) == 0);
    CHECK(sdffont_wrap(SDFFONT_REGULAR, "", size, 100.0f, 0, lines, 16) == 0);

    /* No limit: lines end only at '\n'; an empty line is a line; a '\n' at the end starts none. */
    const char *three = "one two\n\nthree  \n";
    CHECK(sdffont_wrap(SDFFONT_REGULAR, three, size, 0.0f, 0, lines, 16) == 3);
    CHECK(ust_line_is(three, lines, 0, "one two") && ust_line_is(three, lines, 1, "") && ust_line_is(three, lines, 2, "three"));

    /* A width that holds two words but not three. */
    const char *pairs = "gamma delta  one two";
    const float two = sdffont_text_width(SDFFONT_REGULAR, "gamma delta", size, 0) + 1.0f;
    CHECK(sdffont_text_width(SDFFONT_REGULAR, "gamma delta  one", size, 0) > two);
    CHECK(sdffont_wrap(SDFFONT_REGULAR, pairs, size, two, 0, lines, 16) == 2);
    CHECK(ust_line_is(pairs, lines, 0, "gamma delta") && ust_line_is(pairs, lines, 1, "one two"));   /* the spaces at the break: no line's */
    const char *words = "alpha beta gamma delta";
    /* Every line fits, at several widths; and the lines together are the words, in order. */
    for (int w = 40; w < 400; w += 37) {
        const float width = (float)w;
        const int count = sdffont_wrap(SDFFONT_SEMIBOLD, words, size, width, 0, lines, 16);
        CHECK(count >= 1 && count <= 16);
        int letters = 0;
        for (int i = 0; i < count && i < 16; i++) {
            char line[64];
            SDL_strlcpy(line, words + lines[i].start, (size_t)lines[i].length + 1);
            CHECK(lines[i].length == 1 || sdffont_text_width(SDFFONT_SEMIBOLD, line, size, 0) <= width);
            CHECK(i == 0 || lines[i].start >= lines[i - 1].start + lines[i - 1].length);
            for (int c = 0; c < lines[i].length; c++) letters += line[c] != ' ';
        }
        CHECK(letters == 19);   /* alpha beta gamma delta: no letter lost or doubled */
    }
    /* The count is the whole text's even when the array is short (as snprintf), and NULL with 0 only counts. */
    CHECK(sdffont_wrap(SDFFONT_REGULAR, pairs, size, two, 0, lines, 1) == 2);
    CHECK(sdffont_wrap(SDFFONT_REGULAR, pairs, size, two, 0, NULL, 0) == 2);

    /* A word too wide for a line is cut, at least a letter a line, never inside a UTF-8 character. */
    const char *wide = "\xC3\xA9\xC3\xA9\xC3\xA9\xC3\xA9";   /* four e-acutes, two bytes each */
    const int cut = sdffont_wrap(SDFFONT_REGULAR, wide, size, 1.0f, 0, lines, 16);
    CHECK(cut == 4);
    for (int i = 0; i < 4 && i < cut; i++) CHECK(lines[i].start == i * 2 && lines[i].length == 2);
    /* A run with no space longer than a line may hold is broken at the limit. */
    static char run[SDFFONT_WRAP_LINE_BYTES * 2 + 1];
    SDL_memset(run, 'i', sizeof run - 1);
    CHECK(sdffont_wrap(SDFFONT_REGULAR, run, 1.0f, 0.0f, 0, lines, 16) == 2 && lines[0].length == SDFFONT_WRAP_LINE_BYTES);
}

/* A panel with a paragraph: taller when its text needs more lines, the
 * same height from a tick's pass as from a frame's, in both kinds of face. */
static void test_paragraph(void)
{
    static const char LONG[] = "The quick brown fox jumps over the lazy dog, then turns round and does it again and again, "
                               "until the words run to several lines of the panel.";
    UiStyle styles[2] = { ui_style_neon(), ui_style_clean() };
    styles[1].shadow = 0.0f;   /* the soft shadow reaches past the panel on purpose: this is about the words */
    for (int k = 0; k < 2; k++) {
        float height[2][2];   /* [short or long][tick or frame] */
        for (int text = 0; text < 2; text++) {
            for (int pass = 0; pass < 2; pass++) {
                Ui ui;
                ui_init(&ui, &styles[k]);
                UiInput in;
                SDL_zero(in);
                renderer_begin_collect(&g_ust_r, g_ust_batch, RENDERER_MAX_VERTICES);
                ui_begin(&ui, pass == 1 ? &g_ust_r : NULL, pass == 0 ? &in : NULL, UST_DT);
                ui_panel_begin_at(&ui, vec2(100.0f, 100.0f), 420.0f, NULL);
                ui_paragraph(&ui, text == 1 ? LONG : "Short.");
                ui_panel_end(&ui);
                ui_end(&ui);
                height[text][pass] = ui.panel_slot[0].height;   /* a fresh Ui: the one panel has the first slot */
                if (pass == 1) {
                    /* Everything drawn stays inside the panel's width. */
                    Vec2 lo, hi;
                    Uint32 count = 0;
                    (void)renderer_collected(&g_ust_r, &count);
                    CHECK(renderer_vertex_bounds(&g_ust_r, 0, count, &lo, &hi));
                    CHECK(lo.x >= 99.0f && hi.x <= 521.0f && hi.y <= 100.0f + height[text][1] + 1.0f);
                }
            }
            CHECK(height[text][0] == height[text][1]);
        }
        CHECK(height[1][0] > height[0][0] * 2.0f);   /* several lines against one */
    }
}

/* ---- Pins ---------------------------------------------------------------------- */

/* A camera at the origin looking along +z, x to the right, y up: the point
 * (x, y, z) lands at (960 + f x / z, 540 - f y / z). */
static UiView ust_view(void)
{
    return ui_view_perspective(dvec3(0.0, 0.0, 0.0), vec3(1.0f, 0.0f, 0.0f), vec3(0.0f, 1.0f, 0.0f), vec3(0.0f, 0.0f, 1.0f),
                               ui_view_focal(1.2f, 1920.0f), 0.1f, vec2(960.0f, 540.0f));
}

/* Draws one plain pin and gives the bounds of what it drew; false if it drew nothing. */
static bool ust_pin_bounds(Ui *ui, const UiView *view, DVec3 point, Vec2 *lo, Vec2 *hi)
{
    renderer_begin_collect(&g_ust_r, g_ust_batch, RENDERER_MAX_VERTICES);
    ui_begin(ui, &g_ust_r, NULL, 0.0f);
    ui_pin(ui, view, point, "STATION", "412 KM");
    ui_end(ui);
    Uint32 count = 0;
    (void)renderer_collected(&g_ust_r, &count);
    return count > 0 && renderer_vertex_bounds(&g_ust_r, 0, count, lo, hi);
}

static void test_pin_places(void)
{
    const UiStyle styles[2] = { ui_style_neon(), ui_style_clean() };
    const UiView view = ust_view();
    for (int k = 0; k < 2; k++) {
        Ui ui;
        ui_init(&ui, &styles[k]);
        Vec2 lo = { 0 }, hi = { 0 }, at = { 0 };   /* zeroed: a failed check leaves them unwritten */
        /* In the picture: the mark is on the point and the words to its right. */
        const DVec3 ahead = dvec3(-2.0, 1.0, 10.0);
        CHECK(ui_view_project(&view, ahead, &at, NULL));
        CHECK(ust_pin_bounds(&ui, &view, ahead, &lo, &hi));
        CHECK(lo.x <= at.x && lo.x >= at.x - 12.0f && lo.y <= at.y && hi.y >= at.y && hi.x > at.x + 60.0f);
        /* Near the right edge the words go to the LEFT of the mark; all of it stays in the picture. */
        const DVec3 right = dvec3(6.2, 0.0, 10.0);
        CHECK(ui_view_project(&view, right, &at, NULL) && at.x > 1700.0f && at.x < 1880.0f);
        CHECK(ust_pin_bounds(&ui, &view, right, &lo, &hi));
        CHECK(hi.x <= 1920.0f && hi.x <= at.x + 12.0f && lo.x < at.x - 60.0f);
        /* Beyond the edge: an arrow at the edge on the point's side, everything inside the picture. */
        const DVec3 corners[4] = { { 40.0, 0.0, 10.0 }, { -40.0, 0.0, 10.0 }, { 0.0, 40.0, 10.0 }, { 0.0, -40.0, 10.0 } };
        for (int c = 0; c < 4; c++) {
            CHECK(ust_pin_bounds(&ui, &view, corners[c], &lo, &hi));
            CHECK(lo.x >= 0.0f && lo.y >= 0.0f && hi.x <= 1920.0f && hi.y <= 1080.0f);
            if (c == 0) CHECK(hi.x > 1860.0f && lo.x > 1500.0f);
            if (c == 1) CHECK(lo.x < 60.0f && hi.x < 420.0f);
            if (c == 2) CHECK(lo.y < 60.0f && hi.y < 200.0f);    /* up in the world is the top of the picture */
            if (c == 3) CHECK(hi.y > 1020.0f && lo.y > 880.0f);
        }
        /* Behind the camera, to its left: the view refuses it; the arrow is at the left edge. */
        const DVec3 behind = dvec3(-5.0, 0.0, -10.0);
        CHECK(!ui_view_project(&view, behind, &at, NULL));
        CHECK(ust_pin_bounds(&ui, &view, behind, &lo, &hi) && lo.x < 60.0f && lo.x >= 0.0f && hi.x < 420.0f);
        /* Straight behind: still drawn (the arrow points down), inside the picture. */
        CHECK(ust_pin_bounds(&ui, &view, dvec3(0.0, 0.0, -10.0), &lo, &hi) && hi.y > 1020.0f && hi.y <= 1080.0f);
        /* With the arrows off, a pin out of the picture is not drawn; one in it still is. */
        ui_set_pin_arrows(&ui, false);
        CHECK(!ust_pin_bounds(&ui, &view, behind, &lo, &hi) && !ust_pin_bounds(&ui, &view, corners[0], &lo, &hi));
        CHECK(ust_pin_bounds(&ui, &view, ahead, &lo, &hi));
        ui_set_pin_arrows(&ui, true);
        CHECK(ust_pin_bounds(&ui, &view, behind, &lo, &hi));
        /* The large HUD draws a bigger pin (renderer_begin_collect gives the normal style: set after it). */
        CHECK(ust_pin_bounds(&ui, &view, ahead, &lo, &hi));
        const float width = hi.x - lo.x;
        renderer_begin_collect(&g_ust_r, g_ust_batch, RENDERER_MAX_VERTICES);
        g_ust_r.style.hud_large = true;
        ui_begin(&ui, &g_ust_r, NULL, 0.0f);
        ui_pin(&ui, &view, ahead, "STATION", "412 KM");
        ui_end(&ui);
        Uint32 count = 0;
        (void)renderer_collected(&g_ust_r, &count);
        CHECK(renderer_vertex_bounds(&g_ust_r, 0, count, &lo, &hi) && hi.x - lo.x > width * 1.1f);
    }
}

/* Two pins that can be chosen, and what was. */
typedef struct UstPins {
    int station, moon;   /* how many ticks each was chosen */
} UstPins;

static const DVec3 UST_STATION = { -2.0, 1.0, 10.0 }, UST_MOON = { 3.0, -1.0, 10.0 };

static void ust_pins(Ui *ui, UstPins *p)
{
    const UiView view = ust_view();
    if (ui_pin_button(ui, &view, UST_STATION, "STATION", NULL)) p->station++;
    if (ui_pin_button(ui, &view, UST_MOON, "MOON", "384 400 KM")) p->moon++;
}

static void ust_pins_tick(Ui *ui, UstPins *p, const UiInput *in)
{
    ui_begin(ui, NULL, in, UST_DT);
    ust_pins(ui, p);
    ui_end(ui);
}

static void test_pin_button(void)
{
    const UiView view = ust_view();
    Vec2 station = { 0 }, moon = { 0 };   /* zeroed: a failed check leaves them unwritten */
    CHECK(ui_view_project(&view, UST_STATION, &station, NULL) && ui_view_project(&view, UST_MOON, &moon, NULL));
    Ui ui;
    ui_init(&ui, NULL);
    UstPins p = { 0, 0 };
    UiInput in;

    /* THE POINTER: pressed and let go on the moon's words (to the right of its mark). */
    SDL_zero(in);
    in.pointer_valid = true;
    in.pointer_x = moon.x + 40.0f;
    in.pointer_y = moon.y;
    in.held = true;
    ust_pins_tick(&ui, &p, &in);
    CHECK(p.moon == 0 && ui.active == ui_id(&ui, "MOON") && ui_wants_pointer(&ui));
    in.held = false;
    ust_pins_tick(&ui, &p, &in);
    CHECK(p.moon == 1 && p.station == 0 && ui_wants_pointer(&ui));   /* over a pin: the click is not the world's */
    /* On the mark itself counts too; on empty sky nothing is chosen and the world may have the click. */
    in.pointer_x = station.x;
    in.pointer_y = station.y;
    in.held = true;
    ust_pins_tick(&ui, &p, &in);
    in.held = false;
    ust_pins_tick(&ui, &p, &in);
    CHECK(p.station == 1 && p.moon == 1);
    in.pointer_x = 960.0f;
    in.pointer_y = 1000.0f;
    in.held = true;
    ust_pins_tick(&ui, &p, &in);
    CHECK(!ui_wants_pointer(&ui));
    in.held = false;
    ust_pins_tick(&ui, &p, &in);
    CHECK(p.station == 1 && p.moon == 1 && !ui_wants_pointer(&ui));

    /* THE KEYS, no pointer: down takes the first pin, down again the second, confirm chooses it. */
    ui_init(&ui, NULL);
    p = (UstPins){ 0, 0 };
    SDL_zero(in);
    in.nav_y = 1;
    ust_pins_tick(&ui, &p, &in);
    CHECK(ui.focus == ui_id(&ui, "STATION"));
    in.nav_y = 0;
    ust_pins_tick(&ui, &p, &in);
    in.nav_y = 1;
    ust_pins_tick(&ui, &p, &in);
    CHECK(ui.focus == ui_id(&ui, "MOON"));
    in.nav_y = 0;
    in.confirm = true;
    ust_pins_tick(&ui, &p, &in);
    CHECK(p.moon == 1 && p.station == 0);
    /* A frame's pass chooses nothing and draws the pins (the focused one framed: more vertices than a plain pin pair). */
    renderer_begin_collect(&g_ust_r, g_ust_batch, RENDERER_MAX_VERTICES);
    ui_begin(&ui, &g_ust_r, NULL, 0.0f);
    ust_pins(&ui, &p);
    const int acting = ui.acting_pieces;
    ui_end(&ui);
    CHECK(p.moon == 1 && acting == 2 && renderer_stats(&g_ust_r).vertices > 0 && renderer_stats(&g_ust_r).dropped == 0);
}

/* ---- The screen ---------------------------------------------------------------- */

/* What the test screen's pages change: a host's own settings. */
typedef struct UstSettings {
    bool  assist;
    float volume;
    int   detail;
    int   look;
    int   calls[3];   /* how many times each page's function ran */
} UstSettings;

static void ust_page_game(Ui *ui, void *ctx)
{
    UstSettings *s = ctx;
    s->calls[0]++;
    ui_toggle(ui, "ASSIST", &s->assist);
    ui_slider(ui, "VOLUME", &s->volume, 0.0f, 1.0f, 0.1f);
    ui_stepper(ui, "DETAIL", &s->detail, 0, 3);
}

static void ust_page_look(Ui *ui, void *ctx)
{
    static const char *const LOOKS[2] = { "NEON", "CLEAN" };
    UstSettings *s = ctx;
    s->calls[1]++;
    ui_list(ui, LOOKS, 2, &s->look);
    ui_toggle(ui, "ASSIST", &s->assist);   /* the same label as on the first page: a piece of its own */
}

static void ust_page_help(Ui *ui, void *ctx)
{
    static const UiKeyHelp KEYS[3] = { { "W S", "THRUST" }, { "A D", "YAW" }, { "ESC", "PAUSE" } };
    UstSettings *s = ctx;
    s->calls[2]++;
    ui_help(ui, KEYS, 3, 2, "Fly round the station. The assist holds the nose on the way it is going.");
}

static const UiScreenPage UST_PAGES[3] = { { "GAME", ust_page_game }, { "LOOK", ust_page_look }, { "HELP", ust_page_help } };
static const UiKeyHelp UST_FOOTER[2] = { { "B", "BACK" }, { "A", "SELECT" } };
static UiBackdrop g_ust_behind;   /* set by the tests: what the screen has behind it */
static const float UST_WIDTH = 800.0f, UST_TOP = 100.0f;

static UiScreenDesc ust_desc(void)
{
    return (UiScreenDesc){ .title = "OPTIONS", .pages = UST_PAGES, .page_count = 3, .prompts = UST_FOOTER, .prompt_count = 2,
                           .backdrop = &g_ust_behind, .width = UST_WIDTH, .top = UST_TOP, .min_height = 200.0f };
}

/* One tick's pass of the screen alone. Returns what ui_screen returned. */
static bool ust_tick(Ui *ui, UiScreen *screen, UstSettings *s, const UiInput *in)
{
    const UiScreenDesc desc = ust_desc();
    ui_begin(ui, NULL, in, UST_DT);
    const bool shown = ui_screen(screen, ui, &desc, s);
    ui_end(ui);
    return shown;
}

/* One tick with 'in', then one with nothing held: a tap of a pad's button
 * or d-pad, so the next tap of the same direction is a new push. */
static void ust_tap(Ui *ui, UiScreen *screen, UstSettings *s, UiInput in)
{
    ust_tick(ui, screen, s, &in);
    SDL_zero(in);
    ust_tick(ui, screen, s, &in);
}

/* A frame's pass; returns the vertices it took. */
static Uint32 ust_frame(Ui *ui, UiScreen *screen, UstSettings *s)
{
    const UiScreenDesc desc = ust_desc();
    renderer_begin_collect(&g_ust_r, g_ust_batch, RENDERER_MAX_VERTICES);
    ui_begin(ui, &g_ust_r, NULL, 0.0f);
    (void)ui_screen(screen, ui, &desc, s);
    ui_end(ui);
    return renderer_stats(&g_ust_r).vertices;
}

/* THE WHOLE SCREEN FROM A GAMEPAD: no pointer in any tick. */
static void test_screen_pad(void)
{
    g_ust_behind = ui_backdrop_dim(0.6f, 0.2f);
    const UiStyle clean = ui_style_clean();
    Ui ui;
    ui_init(&ui, &clean);
    static UiScreen screen;   /* static: zeroed, which is "shut" */
    SDL_zero(screen);
    UstSettings s = { .assist = false, .volume = 0.5f, .detail = 1 };
    const UiInput none = { 0 };
    UiInput in;

    /* Shut: nothing is called, drawn or wanted. */
    CHECK(!ust_tick(&ui, &screen, &s, &none) && !ui_wants_keys(&ui) && !ui_wants_pointer(&ui));
    CHECK(ust_frame(&ui, &screen, &s) == 0 && s.calls[0] == 0);

    /* Opened: it fades in over UI_SCREEN_FADE, takes the keys and the pointer, and the focus is on its tabs. */
    ui_screen_open(&screen, 0);
    CHECK(ui_screen_is_open(&screen));
    CHECK(ust_tick(&ui, &screen, &s, &none) && screen.shown > 0.0f && screen.shown < 1.0f);
    CHECK(ui_wants_keys(&ui) && ui_wants_pointer(&ui) && ui.focus != 0u && s.calls[0] == 1);
    const Uint32 tabs = ui.focus;
    for (int i = 0; i < 20; i++) ust_tick(&ui, &screen, &s, &none);
    CHECK(screen.shown == 1.0f && screen.page == 0);

    /* Right on the tabs: the next page; left twice: round to the last; right: the first again. */
    in = none;
    in.nav_x = 1;
    ust_tap(&ui, &screen, &s, in);
    CHECK(screen.page == 1 && ui.focus == tabs && s.calls[1] > 0);
    in.nav_x = -1;
    ust_tap(&ui, &screen, &s, in);
    ust_tap(&ui, &screen, &s, in);
    CHECK(screen.page == 2 && s.calls[2] > 0);
    in.nav_x = 1;
    ust_tap(&ui, &screen, &s, in);
    CHECK(screen.page == 0);

    /* Down into the page: the switch. Confirm flips it. */
    in = none;
    in.nav_y = 1;
    ust_tap(&ui, &screen, &s, in);
    CHECK(ui.focus != tabs && ui.focus != 0u && !s.assist);
    in = none;
    in.confirm = true;
    ust_tap(&ui, &screen, &s, in);
    CHECK(s.assist);
    /* Down: the slider. Right twice: two steps up; left: one down. The page did not turn. */
    in = none;
    in.nav_y = 1;
    ust_tap(&ui, &screen, &s, in);
    in = none;
    in.nav_x = 1;
    ust_tap(&ui, &screen, &s, in);
    ust_tap(&ui, &screen, &s, in);
    CHECK(SDL_fabsf(s.volume - 0.7f) < 0.001f && screen.page == 0);
    in.nav_x = -1;
    ust_tap(&ui, &screen, &s, in);
    CHECK(SDL_fabsf(s.volume - 0.6f) < 0.001f);
    /* Down: the stepper; right: one more. Down again: round to the tabs. */
    in = none;
    in.nav_y = 1;
    ust_tap(&ui, &screen, &s, in);
    in = none;
    in.nav_x = 1;
    ust_tap(&ui, &screen, &s, in);
    CHECK(s.detail == 2);
    in = none;
    in.nav_y = 1;
    ust_tap(&ui, &screen, &s, in);
    CHECK(ui.focus == tabs);

    /* The shoulders turn the page from INSIDE a page, once a press however long held, and bring the focus up. */
    in = none;
    in.nav_y = 1;
    ust_tap(&ui, &screen, &s, in);
    CHECK(ui.focus != tabs);
    in = none;
    in.tab = 1;
    for (int i = 0; i < 40; i++) ust_tick(&ui, &screen, &s, &in);
    CHECK(screen.page == 1 && ui.focus == tabs);
    ust_tick(&ui, &screen, &s, &none);
    in.tab = -1;
    ust_tap(&ui, &screen, &s, in);
    ust_tap(&ui, &screen, &s, in);
    CHECK(screen.page == 2);
    /* The second page's ASSIST is its own piece: down to the list's two rows, then to it, and flip it back. */
    in.tab = -1;
    ust_tap(&ui, &screen, &s, in);
    CHECK(screen.page == 1);
    in = none;
    in.nav_y = 1;
    ust_tap(&ui, &screen, &s, in);
    ust_tap(&ui, &screen, &s, in);
    in = none;
    in.confirm = true;
    ust_tap(&ui, &screen, &s, in);
    CHECK(s.look == 1 && s.assist);
    in = none;
    in.nav_y = 1;
    ust_tap(&ui, &screen, &s, in);
    in = none;
    in.confirm = true;
    ust_tap(&ui, &screen, &s, in);
    CHECK(!s.assist);

    /* A frame's pass draws it and changes nothing. */
    const UstSettings before = s;
    const UiScreen screen_before = screen;
    CHECK(ust_frame(&ui, &screen, &s) > 500);
    CHECK(s.assist == before.assist && s.volume == before.volume && s.detail == before.detail && s.look == before.look);
    CHECK(same_bytes(&screen, &screen_before, sizeof screen));

    /* Back shuts it: at once it takes no input (a held confirm does nothing), it fades, then is gone. */
    in = none;
    in.back = true;
    CHECK(ust_tick(&ui, &screen, &s, &in) && !ui_screen_is_open(&screen));
    in = none;
    in.confirm = true;
    CHECK(ust_tick(&ui, &screen, &s, &in) && !s.assist && !ui_wants_keys(&ui) && !ui_wants_pointer(&ui));
    CHECK(ust_frame(&ui, &screen, &s) > 0);            /* still fading out */
    for (int i = 0; i < 20; i++) ust_tick(&ui, &screen, &s, &none);
    CHECK(screen.shown == 0.0f && !ust_tick(&ui, &screen, &s, &none) && ust_frame(&ui, &screen, &s) == 0);

    /* Opened by the very press of back: that press does not shut it again. A page may take back for itself. */
    ui_screen_open(&screen, -1);
    CHECK(screen.page == 1);                            /* below 0: the page it was on */
    in = none;
    in.back = true;
    ust_tick(&ui, &screen, &s, &in);
    CHECK(ui_screen_is_open(&screen));
    ust_tick(&ui, &screen, &s, &none);
    ui_begin(&ui, NULL, &in, UST_DT);
    CHECK(ui_take_back(&ui) && !ui_take_back(&ui));     /* taken once */
    const UiScreenDesc desc = ust_desc();
    (void)ui_screen(&screen, &ui, &desc, &s);
    ui_end(&ui);
    CHECK(ui_screen_is_open(&screen));                  /* the screen saw no back */
    ust_tick(&ui, &screen, &s, &in);
    CHECK(!ui_screen_is_open(&screen));
}

/* The pointer: a click on a tab chooses its page; the picture stays in
 * bounds; the vertices are under a written bound; a backdrop is drawn. */
static void test_screen_pointer_and_picture(void)
{
    const UiStyle styles[2] = { ui_style_neon(), ui_style_clean() };
    for (int k = 0; k < 2; k++) {
        g_ust_behind = ui_backdrop_dim(0.6f, 0.2f);
        Ui ui;
        ui_init(&ui, &styles[k]);
        UiScreen screen;
        SDL_zero(screen);
        UstSettings s = { .volume = 0.5f };
        const UiInput none = { 0 };
        ui_screen_open(&screen, 0);
        for (int i = 0; i < 20; i++) ust_tick(&ui, &screen, &s, &none);

        /* Where the tabs are: the picture's own bounds tell (the panel is centred, UST_TOP down). */
        const Uint32 with_dim = ust_frame(&ui, &screen, &s);
        g_ust_behind = ui_backdrop_stars(1u);
        const Uint32 with_stars = ust_frame(&ui, &screen, &s);
        CHECK(with_stars > with_dim + 300);              /* the stars are behind it */
        CHECK(with_stars <= 9000 && renderer_stats(&g_ust_r).dropped == 0);
        if (with_stars > 9000) fprintf(stderr, "  style %d: %u vertices\n", k, (unsigned)with_stars);

        /* A click on the third tab: the row of tabs is under the title; its third third is HELP. */
        const float heading = styles[k].text_heading * 1.6f, rule = SDL_max(styles[k].edge_width, 1.0f);
        const float tab_y = UST_TOP + styles[k].padding + heading + rule + 2.0f * styles[k].row_gap + styles[k].text_body;
        UiInput in = none;
        in.pointer_valid = true;
        in.pointer_x = 960.0f + UST_WIDTH * 0.3f;
        in.pointer_y = tab_y;
        in.held = true;
        ust_tick(&ui, &screen, &s, &in);
        in.held = false;
        ust_tick(&ui, &screen, &s, &in);
        CHECK(screen.page == 2);
        in.pointer_x = 960.0f - UST_WIDTH * 0.3f;
        in.held = true;
        ust_tick(&ui, &screen, &s, &in);
        in.held = false;
        ust_tick(&ui, &screen, &s, &in);
        CHECK(screen.page == 0);
        /* The pointer far from the panel is still the screen's while it is open. */
        in.pointer_x = 20.0f;
        in.pointer_y = 1060.0f;
        ust_tick(&ui, &screen, &s, &in);
        CHECK(ui_wants_pointer(&ui));
    }
}

/* ---- The adapters' new field --------------------------------------------------- */

static void test_adapters(void)
{
    static HostInput host;
    SDL_zero(host);
    UiInput ui;
    ui_input_from_host(&ui, &host, false);
    CHECK(ui.tab == 0);
    SDL_Event key;
    SDL_zero(key);
    key.type = SDL_EVENT_KEY_DOWN;
    key.key.scancode = SDL_SCANCODE_PAGEDOWN;
    host_input_event(&host, &key);
    host_input_tick(&host);
    ui_input_from_host(&ui, &host, false);
    CHECK(ui.tab == 1);
    key.key.scancode = SDL_SCANCODE_PAGEUP;
    host_input_event(&host, &key);
    host_input_tick(&host);
    ui_input_from_host(&ui, &host, false);
    CHECK(ui.tab == 0);   /* both held: neither */

    /* A game's Input as a pad fills it: the d-pad or the stick is menu_x /
     * menu_y, A is CONFIRM, B is BACK, the shoulders the two fixed page
     * actions. Nothing here asks a pad: what is in the Input is all there is. */
    static Input in;   /* static: zeroed, and an Input is not small */
    in.menu_x = 1.0f;
    in.pressed[ACTION_CONFIRM] = true;
    ui_input_from_actions(&ui, &in);
    CHECK(ui.nav_x == 1 && ui.nav_y == 0 && ui.confirm && !ui.back && ui.tab == 0 && !ui.pointer_valid);
    in.menu_x = 0.0f;
    in.menu_y = -1.0f;
    in.pressed[ACTION_CONFIRM] = false;
    in.pressed[ACTION_BACK] = true;
    ui_input_from_actions(&ui, &in);
    CHECK(ui.nav_x == 0 && ui.nav_y == -1 && !ui.confirm && ui.back);
    /* The pages, from the Input alone (as a bot or a replay fills it). */
    in.down[ACTION_MENU_PAGE_NEXT] = true;
    ui_input_from_actions(&ui, &in);
    CHECK(ui.tab == 1);
    in.down[ACTION_MENU_PAGE_PREV] = true;
    ui_input_from_actions(&ui, &in);
    CHECK(ui.tab == 0);   /* both held: neither */
    in.down[ACTION_MENU_PAGE_NEXT] = false;
    ui_input_from_actions(&ui, &in);
    CHECK(ui.tab == -1);
    /* Their fixed bindings: Page Up / Page Down and a pad's shoulders, never rebound. */
    static Input bound;
    input_init(&bound);
    CHECK(bound.keys[ACTION_MENU_PAGE_PREV][0] == SDL_SCANCODE_PAGEUP && bound.keys[ACTION_MENU_PAGE_NEXT][0] == SDL_SCANCODE_PAGEDOWN);
    CHECK(bound.pads[ACTION_MENU_PAGE_PREV][0] == SDL_GAMEPAD_BUTTON_LEFT_SHOULDER);
    CHECK(bound.pads[ACTION_MENU_PAGE_NEXT][0] == SDL_GAMEPAD_BUTTON_RIGHT_SHOULDER);
    CHECK(!input_action_rebindable(ACTION_MENU_PAGE_PREV) && !input_action_rebindable(ACTION_MENU_PAGE_NEXT));
}

int main(void)
{
    test_style_refusals();
    test_style_values();
    test_style_files();
    test_wrap();
    test_paragraph();
    test_pin_places();
    test_pin_button();
    test_screen_pad();
    test_screen_pointer_and_picture();
    test_adapters();
    return test_finish();
}
