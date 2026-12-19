/* =============================================================================
 * tests/test_title.c: a screen as a table of parts (ui/screen_layout.h), and
 * the title made of one (ui/title_layout.h, states/title.c)
 *
 * Headless: the drawing goes into a renderer that only collects vertices.
 *   - the table: adding, finding, removing, reordering, a full table;
 *   - the default title's table and the three other layouts: every part
 *     inside the picture with a long name and a full menu, and the menu's
 *     pointer boxes where its rows are drawn;
 *   - words: the zero ScreenWords draws what font_draw_text draws, a part
 *     in the interface's layer lands there, the real font draws;
 *   - the menu's place: a zeroed Menu and one placed at the screen's middle
 *     draw the same vertices (every other screen keeps its menu);
 *   - THE DEFAULT IS UNCHANGED, for the game this test is built with: the
 *     title state's draw is compared, vertex for vertex and bit for bit,
 *     with ti_title_043 below: the title's drawing as it was written in
 *     states/title.c up to engine 0.43, before there was a table, copied
 *     here and kept as the reference. Six moments (the glow-up's start and
 *     middle, the lit logo, the sweep, late) with four menu selections.
 *   - the hooks: a game naming GAME_SCREEN_LAYOUT gets its own table (still
 *     with a menu, still inside the picture), and its GAME part draws;
 *   - the tick hook (GAME_SCREEN_TICK, put in place for the test with
 *     app_screen_tick_hook_set): asked once a tick while the title is on
 *     top, the menus' clock rising a tick at a time; the sounds it asks for
 *     reach the mixer's voices (a stream with no device behind it), heard
 *     at the settings' volume; a screen opened over the title takes the
 *     calls; without a hook nothing plays; screen_sounds_add's limits.
 *
 * THE RECORDED BASELINE (TI_RECORDED): the vertex count, the run count and
 * st_sums of the vertices that the title drew, for the sample game and the
 * starter, printed by this test from states/title.c as it was before it was
 * changed (recorded again at 0.55, when the two games' names, which the title
 * draws, became PERDIA SAMPLE and PERDIA STARTER). tests/screen_test.h tells the method (the other screens' tests
 * follow it) and holds what the tests share: the zeroed App st_app, the
 * collecting renderer, st_bounds, st_sums and st_check_recorded (sums
 * compared with a tolerance, recorded again on 2026-12-04: the same on
 * every machine, where the rounded hash before them was not).
 *
 * Names carry a ti_ prefix (the shared ones st_): this test is built with
 * every game, and test_common.h brings in that game's own headers.
 * ============================================================================= */

#include "screen_test.h"

#include <SDL3/SDL.h>
#include "audio/audio.h"   /* the mixer the tick hook's sounds reach */
#include "core/app.h"
#include "core/tuning.h"
#include "game/game_info.h"
#include "render/font.h"
#include "render/layer.h"
#include "render/neon.h"
#include "states/state.h"
#include "ui/theme.h"
#include "ui/title_layout.h"

/* ---- The table ---------------------------------------------------------------- */

static void test_table(void)
{
    ScreenLayout l;
    screen_layout_clear(&l);
    CHECK(l.count == 0 && screen_layout_find(&l, SCREEN_PART_MENU, -1) == -1);
    CHECK(screen_layout_part(&l, SCREEN_PART_MENU, -1) == NULL);
    CHECK(!screen_layout_remove(&l, 0) && !screen_layout_move(&l, 0, 0));

    ScreenPart p = screen_part(SCREEN_PART_HEADING, 0, HUD_TOP_CENTRE, vec2(0.0f, 100.0f), 80.0f);
    CHECK(p.align == FONT_ALIGN_CENTER && p.words.lit && p.words.role == SCREEN_ROLE_HEADING);
    CHECK(screen_layout_add(&l, &p) == 0);
    p = screen_part(SCREEN_PART_TEXT, 3, HUD_BOTTOM_RIGHT, vec2(-40.0f, -60.0f), 20.0f);
    CHECK(p.align == FONT_ALIGN_RIGHT && !p.words.lit);
    CHECK(screen_layout_add(&l, &p) == 1);
    p = screen_part(SCREEN_PART_TEXT, 5, HUD_TOP_LEFT, vec2(40.0f, 60.0f), 20.0f);
    CHECK(p.align == FONT_ALIGN_LEFT);
    CHECK(screen_layout_add(&l, &p) == 2);
    p = screen_part(SCREEN_PART_GAME, 9, HUD_CENTRE, vec2(0.0f, 0.0f), 0.0f);
    CHECK(screen_layout_add(&l, &p) == 3 && l.count == 4);

    /* Finding: by kind, and by kind and id. */
    CHECK(screen_layout_find(&l, SCREEN_PART_TEXT, -1) == 1);
    CHECK(screen_layout_find(&l, SCREEN_PART_TEXT, 5) == 2);
    CHECK(screen_layout_find(&l, SCREEN_PART_TEXT, 4) == -1);
    CHECK(screen_layout_find(&l, SCREEN_PART_GAME, 9) == 3);
    CHECK(screen_layout_part(&l, SCREEN_PART_TEXT, 5) == &l.parts[2]);
    const Vec2 at = screen_part_place(&l.parts[1]);
    CHECK(at.x == (float)GAME_WIDTH - 40.0f && at.y == (float)GAME_HEIGHT - 60.0f);

    /* The order: the last to the front, and back; a part between shifts by one. */
    CHECK(screen_layout_move(&l, 3, 0));
    CHECK(l.parts[0].kind == SCREEN_PART_GAME && l.parts[1].kind == SCREEN_PART_HEADING && l.parts[3].id == 5);
    CHECK(screen_layout_move(&l, 0, 2));
    CHECK(l.parts[0].kind == SCREEN_PART_HEADING && l.parts[1].id == 3 && l.parts[2].kind == SCREEN_PART_GAME && l.parts[3].id == 5);
    CHECK(!screen_layout_move(&l, 0, 4) && !screen_layout_move(&l, -1, 0) && l.count == 4);

    /* Removing: the later parts move up, the freed place is zero again. */
    CHECK(screen_layout_remove(&l, 1));
    CHECK(l.count == 3 && l.parts[1].kind == SCREEN_PART_GAME && l.parts[2].id == 5);
    ScreenPart zero;
    SDL_memset(&zero, 0, sizeof zero);
    CHECK(same_bytes(&l.parts[3], &zero, sizeof zero));
    CHECK(!screen_layout_remove(&l, 3) && !screen_layout_remove(&l, -1));

    /* A full table refuses more, cleanly, and keeps what it has. */
    while (l.count < SCREEN_PARTS_MAX) CHECK(screen_layout_add(&l, &p) == l.count - 1);
    CHECK(screen_layout_add(&l, &p) == -1 && l.count == SCREEN_PARTS_MAX);
    CHECK(l.parts[0].kind == SCREEN_PART_HEADING);

    /* A part's own words are cut to fit and still end in '\0'. */
    char long_words[SCREEN_TEXT_LEN * 2];
    memset(long_words, 'A', sizeof long_words - 1);
    long_words[sizeof long_words - 1] = '\0';
    screen_part_set_text(&p, long_words);
    CHECK(strlen(p.text) == SCREEN_TEXT_LEN - 1);
    screen_part_set_text(&p, NULL);
    CHECK(p.text[0] == '\0');
}

/* ---- The layouts' geometry ------------------------------------------------------ */

/* Numbers filled by hand: the engine's own defaults (src/core/tuning_engine.cfg). */
static const TitleNumbers TI_NUMBERS = {
    .logo_y = 115.0f, .logo_size = 130.0f, .logo_margin = 100.0f, .logo_line_y = 285.0f, .logo_line_width = 3.0f,
    .logo_line_dim = 1.3f, .sweep_y = 195.0f, .sweep_width = 90.0f, .sweep_height = 300.0f, .sweep_angle = 0.25f,
    .sweep_margin = 100.0f, .subtitle_y = 308.0f, .subtitle_size = 28.0f, .menu_y = 470.0f, .menu_width = 620.0f,
    .row_height = 66.0f, .hiscore_y = 930.0f, .hiscore_size = 28.0f, .hint_y = 1010.0f, .hint_size = 22.0f,
};

static const char *const TI_ROWS[FRONT_MENU_MAX] = { "PLAY", "HOW TO PLAY", "HIGH SCORES", "ACHIEVEMENTS", "SETTINGS",
                                                     "CHAPTERS", "LOAD", "CREDITS", "EXTRAS", "QUIT" };

static void test_default_table(void)
{
    ScreenLayout l;
    title_layout_default(&l, &TI_NUMBERS);
    static const ScreenPartKind ORDER[] = { SCREEN_PART_BACKDROP, SCREEN_PART_HEADING, SCREEN_PART_RULE, SCREEN_PART_SWEEP,
                                            SCREEN_PART_TEXT, SCREEN_PART_MENU, SCREEN_PART_TEXT, SCREEN_PART_HINT };
    REQUIRE(l.count == (int)SDL_arraysize(ORDER));
    for (int i = 0; i < l.count; i++) {
        CHECK(l.parts[i].kind == ORDER[i]);
        CHECK(st_theme_words(&l.parts[i]));   /* the theme's face and layer (the arcade look by default) */
    }
    CHECK(l.parts[4].id == TITLE_TEXT_TAGLINE && l.parts[6].id == TITLE_TEXT_HISCORE);
    CHECK(l.parts[0].backdrop == SCREEN_BACKDROP_GAME);
    const ScreenPart *menu = screen_layout_part(&l, SCREEN_PART_MENU, -1);
    REQUIRE(menu != NULL);
    const Vec2 at = screen_part_place(menu);
    CHECK(at.x == (float)GAME_WIDTH * 0.5f && at.y == 470.0f && menu->width == 620.0f && menu->height == 66.0f);
    CHECK(l.parts[1].width == (float)GAME_WIDTH - 200.0f);   /* the room a long name is fitted to */

    /* Made twice, the same bytes (a game with no hook is compared with it below). */
    ScreenLayout again;
    title_layout_default(&again, &TI_NUMBERS);
    CHECK(same_bytes(&l, &again, sizeof l));
}

/* One layout with 'rows' menu rows: every part's box in the picture, its
 * vertices too, and the pointer's rows where the rows are drawn. */
static void ti_check_layout(const ScreenLayout *l, int rows, const char *name)
{
    static Menu menu;   /* static: zeroed, as a screen's Menu starts */
    SDL_memset(&menu, 0, sizeof menu);
    menu_init(&menu, rows, 0);
    CHECK(screen_layout_place_menu(l, &menu));
    MenuItemView items[FRONT_MENU_MAX];
    SDL_memset(items, 0, sizeof items);
    for (int i = 0; i < rows; i++) items[i].label = TI_ROWS[i];
    items[3].value = "12/40";
    const ScreenContent c = {
        .heading = name, .hint = "ARROWS: CHOOSE   SPACE / ENTER: OK   ESC: BACK",
        .words = { [TITLE_TEXT_TAGLINE] = "A LINE UNDER THE LOGO THAT IS RATHER LONG TOO",
                   [TITLE_TEXT_HISCORE] = "HI SCORE SURVIVAL NIGHTMARE  AAA 1234567" },
        .menu = &menu, .items = items, .light = 1.0f, .sweep = 0.5f, .time = 1.0f,
    };
    for (int i = 0; i < l->count; i++) {
        const ScreenBox box = screen_layout_box(l, i, &c);
        /* A hundredth of a unit of slack: words fitted to their width by one division may round a hair wider
         * (the real font's sizes most of all), and the sweep follows the heading's width. */
        CHECK(st_inside(box, 0.01f));
        if (l->parts[i].kind == SCREEN_PART_SWEEP) continue;   /* (no dot picture here: nothing drawn; its box may pass the logo's ends) */
        CHECK(box.w > 0.0f && box.h > 0.0f);
        Renderer *r = st_collect();
        screen_part_draw(r, l, i, &c);
        if (l->parts[i].kind == SCREEN_PART_BACKDROP) continue;   /* (no callback: nothing drawn) */
        const Uint32 n = st_collected();
        CHECK(n > 0);
        /* What was drawn lies in the picture, and about its box: strokes
         * are a little wider than their lines, descenders hang below, the
         * selected row's chevrons stand outside the row. */
        const ScreenBox drawn = st_bounds(0, n);
        CHECK(st_inside(drawn, 0.0f));
        const float slack = l->parts[i].kind == SCREEN_PART_MENU ? 110.0f : 70.0f;
        CHECK(drawn.x >= box.x - slack && drawn.x + drawn.w <= box.x + box.w + slack);
        CHECK(drawn.y >= box.y - slack && drawn.y + drawn.h <= box.y + box.h + slack);
    }

    /* The pointer: the middle of each drawn row is that row, and nowhere else. */
    const int at = screen_layout_find(l, SCREEN_PART_MENU, -1);
    const ScreenBox box = screen_layout_box(l, at, &c);
    const float text = tune.menu_text_size;
    for (int i = 0; i < rows; i++) {
        const float size = l->parts[at].size > 0.0f ? l->parts[at].size : text;
        const float y = menu_row_y(&menu, box.y, i) + size * 0.5f;
        CHECK(menu_row_at(&menu, box.x + box.w * 0.5f, y) == i);
        CHECK(menu_row_at(&menu, box.x + 4.0f, y) == i && menu_row_at(&menu, box.x + box.w - 4.0f, y) == i);
        CHECK(menu_row_at(&menu, box.x - 200.0f, y) == -1 && menu_row_at(&menu, box.x + box.w + 200.0f, y) == -1);
        /* And the row's words are drawn there: row i selected, its vertices straddle y. */
        menu.selected = i;
        Renderer *r = st_collect();
        const MenuItemView one = items[i];
        MenuItemView blank[FRONT_MENU_MAX];
        SDL_memset(blank, 0, sizeof blank);
        for (int k = 0; k < rows; k++) blank[k].label = "";
        blank[i] = one;
        const ScreenContent only = { .menu = &menu, .items = blank, .light = 1.0f, .time = 1.0f };
        screen_part_draw(r, l, at, &only);
        const ScreenBox row = st_bounds(0, st_collected());
        CHECK(row.y < y && row.y + row.h > y && row.y > y - size && row.y + row.h < y + size);
        CHECK(row.x >= box.x - 110.0f && row.x + row.w <= box.x + box.w + 110.0f);
    }
    CHECK(menu_row_at(&menu, box.x + box.w * 0.5f, box.y - 80.0f) == -1);
    CHECK(menu_row_at(&menu, box.x + box.w * 0.5f, box.y + box.h + 80.0f) == -1);
}

static void test_layouts(void)
{
    static void (*const PRESETS[])(ScreenLayout *) = { NULL, title_layout_left, title_layout_low, title_layout_poster };
    static const char *const NAMES[] = { "PERDIA ENGINE", "NEON SOMETHING WITH A VERY LONG NAME" };
    for (int k = 0; k < (int)SDL_arraysize(PRESETS); k++) {
        for (int name = 0; name < 2; name++) {
            ScreenLayout l;
            title_layout_default(&l, &TI_NUMBERS);
            if (PRESETS[k] != NULL) PRESETS[k](&l);
            CHECK(l.count == 8);   /* a layout moves parts: it adds and removes none */
            ti_check_layout(&l, 6, NAMES[name]);
            /* A full menu: the other layouts hold it. (The default is the title as it was, and
             * that has room for eight rows: ten run off the bottom, as they always did.) */
            ti_check_layout(&l, PRESETS[k] != NULL ? FRONT_MENU_MAX : 8, NAMES[name]);
            ti_check_layout(&l, 1, NAMES[name]);
        }
    }
    /* The left layout: everything but the bottom lines within the left third and a little. */
    ScreenLayout l;
    title_layout_default(&l, &TI_NUMBERS);
    title_layout_left(&l);
    const ScreenContent c = { .heading = NAMES[1], .words = { [TITLE_TEXT_TAGLINE] = "A LINE" } };
    const ScreenBox logo = screen_layout_box(&l, screen_layout_find(&l, SCREEN_PART_HEADING, -1), &c);
    CHECK(logo.x == 120.0f && logo.x + logo.w <= 720.5f);
    const ScreenBox rule = screen_layout_box(&l, screen_layout_find(&l, SCREEN_PART_RULE, -1), &c);
    CHECK(SDL_fabsf(rule.x - logo.x) < 0.01f && SDL_fabsf(rule.w - logo.w) < 0.01f);   /* the line is as long as the logo */

    /* A layout on a table that lacks parts: nothing happens to what is not there. */
    screen_layout_clear(&l);
    title_layout_left(&l);
    title_layout_low(&l);
    title_layout_poster(&l);
    CHECK(l.count == 0);
    static Menu menu;
    CHECK(!screen_layout_place_menu(&l, &menu));
}

/* ---- Words and the menu's place ---------------------------------------------------- */

static void test_words(void)
{
    /* The zero words: font_draw_text in the theme's heading colour, bit for bit. */
    ScreenWords w;
    SDL_memset(&w, 0, sizeof w);
    font_draw_text(st_collect(), "NEON Words 123", vec2(300.0f, 200.0f), 64.0f, FONT_ALIGN_CENTER, ui_theme()->heading);
    const Uint32 n = st_collected();
    SDL_memcpy(st_reference, st_buffer, n * sizeof st_buffer[0]);
    screen_words_draw(st_collect(), &w, "NEON Words 123", vec2(300.0f, 200.0f), 64.0f, FONT_ALIGN_CENTER, 2.0f);
    CHECK(n > 0 && st_collected() == n && same_bytes(st_reference, st_buffer, n * sizeof st_buffer[0]));
    CHECK(screen_words_width(&w, "NEON", 60.0f) == font_text_width("NEON", 60.0f));

    /* Lit: the colour times the light, over 'dim'. */
    w.lit = true;
    w.dim = 2.0f;
    const Color lit = screen_words_color(&w, 3.0f);
    CHECK(lit.r == ui_theme()->heading.r * 1.5f);
    w.role = SCREEN_ROLE_OWN;
    w.color = (Color){ 0.2f, 0.4f, 0.6f, 1.0f };
    w.lit = false;
    CHECK(screen_words_color(&w, 3.0f).g == 0.4f);

    /* Another face, a gradient and a shadow: more is drawn (the shadow is a second pass). */
    w.face = SCREEN_FACE_ROUND;
    screen_words_draw(st_collect(), &w, "Round", vec2(300.0f, 200.0f), 64.0f, FONT_ALIGN_LEFT, 1.0f);
    const Uint32 plain = st_collected();
    w.style.shadow = (Color){ 0.0f, 0.0f, 0.0f, 0.7f };
    w.style.color_low = (Color){ 1.0f, 0.4f, 0.1f, 1.0f };
    screen_words_draw(st_collect(), &w, "Round", vec2(300.0f, 200.0f), 64.0f, FONT_ALIGN_LEFT, 1.0f);
    CHECK(plain > 0 && st_collected() > plain * 2 - 1);

    /* The real font, in the interface's layer: its vertices are there, and the scene is in force again after. */
    w.face = SCREEN_FACE_REAL_BOLD;
    w.layer = RENDER_LAYER_UI;
    Renderer *r = st_collect();
    screen_words_draw(r, &w, "Real", vec2(300.0f, 200.0f), 64.0f, FONT_ALIGN_LEFT, 1.0f);
    CHECK(st_collected() == 4 * 6 && renderer_layer_vertices(r, RENDER_LAYER_UI) == 4 * 6);
    CHECK(renderer_layer(r) == RENDER_LAYER_SCENE);
    CHECK(screen_words_width(&w, "Real", 64.0f) > 0.0f && screen_words_width(&w, NULL, 64.0f) == 0.0f);
}

static void test_menu_place(void)
{
    static const MenuItemView ITEMS[3] = { { .label = "ONE" }, { .label = "TWO", .value = "2" }, { .label = "THREE", .bar = 2, .bar_max = 5 } };
    static Menu plain, placed;
    SDL_memset(&plain, 0, sizeof plain);
    SDL_memset(&placed, 0, sizeof placed);
    menu_init(&plain, 3, 1);
    menu_init(&placed, 3, 1);
    /* The middle of the screen, centred, the display face: what zero means. */
    placed.x = (float)GAME_WIDTH * 0.5f;
    placed.align = MENU_ALIGN_CENTRE;
    placed.face = MENU_FACE_DISPLAY;
    for (int sel = 0; sel < 3; sel++) {
        plain.selected = placed.selected = sel;
        menu_draw(&plain, st_collect(), ITEMS, 300.0f, 500.0f, 0.4f);
        const Uint32 n = st_collected();
        SDL_memcpy(st_reference, st_buffer, n * sizeof st_buffer[0]);
        menu_draw(&placed, st_collect(), ITEMS, 300.0f, 500.0f, 0.4f);
        CHECK(n > 0 && st_collected() == n && same_bytes(st_reference, st_buffer, n * sizeof st_buffer[0]));
    }
    menu_set_area(&plain, 300.0f, 500.0f);
    menu_set_area(&placed, 300.0f, 500.0f);
    for (int x = 500; x < 1500; x += 7) CHECK(menu_row_at(&plain, (float)x, 330.0f) == menu_row_at(&placed, (float)x, 330.0f));

    /* Left-aligned at x: the rows start there (the selected row's chevron stands before it). */
    placed.x = 200.0f;
    placed.align = MENU_ALIGN_LEFT;
    placed.selected = 0;
    menu_draw(&placed, st_collect(), ITEMS, 300.0f, 500.0f, 0.4f);
    ScreenBox b = st_bounds(0, st_collected());
    CHECK(b.x > 100.0f && b.x < 200.0f && b.x + b.w > 690.0f && b.x + b.w < 800.0f);
    CHECK(menu_row_at(&placed, 210.0f, 330.0f) == 0 && menu_row_at(&placed, 690.0f, 330.0f) == 0 && menu_row_at(&placed, 900.0f, 330.0f) == -1);
    /* Right-aligned at x: they end there. */
    placed.x = 1800.0f;
    placed.align = MENU_ALIGN_RIGHT;
    menu_draw(&placed, st_collect(), ITEMS, 300.0f, 500.0f, 0.4f);
    b = st_bounds(0, st_collected());
    CHECK(b.x + b.w > 1800.0f && b.x + b.w < 1900.0f && b.x > 1200.0f && b.x < 1310.0f);
    CHECK(menu_row_at(&placed, 1790.0f, 330.0f) == 0 && menu_row_at(&placed, 1310.0f, 330.0f) == 0 && menu_row_at(&placed, 1100.0f, 330.0f) == -1);
}

/* ---- This game's title ------------------------------------------------------------ */

typedef struct TiMoment {
    Uint64 tick;       /* the menus' clock */
    int    selected;   /* the menu's row */
} TiMoment;
static const TiMoment TI_MOMENTS[] = { { 0, 0 }, { 40, 0 }, { 200, 0 }, { 200, 3 }, { 510, 1 }, { 3000, 5 } };
enum { TI_MOMENT_COUNT = sizeof TI_MOMENTS / sizeof TI_MOMENTS[0] };

/* Sets the App's clock and the title menu's row for moment 'm' and starts collecting into the App's renderer. */
static void ti_moment(int m)
{
    st_app.ui_ticks = TI_MOMENTS[m].tick;
    st_app.ui_time = app_ui_time(st_app.ui_ticks);
    st_app.screens.title.menu.selected = SDL_min(TI_MOMENTS[m].selected, st_app.screens.title.menu.count - 1);
    renderer_begin_collect(&st_app.renderer, st_buffer, RENDERER_MAX_VERTICES);
}

#ifndef GAME_SCREEN_LAYOUT
typedef struct TiGame {
    const char *name;   /* GAME_NAME */
    StRecorded  moments[TI_MOMENT_COUNT];
} TiGame;
static const TiGame TI_RECORDED[] = {
    { "PERDIA SAMPLE", {
        { 6066, 54, { 8214595.5310, 5749256.0356, 582045.0205, 581943.5654, 424317.9477, 625687.9143, 634838.1284, 301325.2182 } },
        { 6066, 54, { 8215043.9390, 5758891.0763, 582045.0205, 581943.5654, 463648.7129, 635520.6056, 666302.7399, 305689.9494 } },
        { 6066, 54, { 8113086.1785, 5783424.1879, 582045.0205, 581943.5654, 483946.5716, 640595.0702, 682541.0282, 301007.9629 } },
        { 6066, 54, { 8112419.2276, 5790701.4482, 582045.0205, 581943.5654, 504297.0481, 627959.2271, 682186.3987, 301007.9629 } },
        { 6072, 56, { 8165232.6798, 5794268.7165, 582596.5332, 582555.5117, 500703.0706, 633145.6995, 684884.4736, 306195.4775 } },
        { 6066, 54, { 8019976.3357, 5739337.4334, 582045.0205, 581943.5654, 499051.3265, 645077.6234, 695282.1814, 299035.8196 } } } },
    { "PERDIA STARTER", {   /* a world (core/project.h): ENTER, no high scores, no achievements, no hi-score line */
        { 4836, 54, { 6452185.0386, 4221211.5050, 463970.6621, 463869.2070, 350040.8466, 429184.6064, 404106.9038, 197089.4531 } },
        { 4836, 54, { 6452628.9057, 4230846.5458, 463970.6621, 463869.2070, 392404.1696, 439775.4372, 437997.5615, 201454.1843 } },
        { 4836, 54, { 6350681.1639, 4255379.6573, 463970.6621, 463869.2070, 414267.0736, 445241.1632, 455487.8862, 196772.1978 } },
        { 4836, 54, { 6350309.4810, 4262795.7603, 463970.6621, 463869.2070, 410537.2454, 447823.3519, 455774.7958, 196772.1978 } },
        { 4842, 56, { 6402459.4008, 4265294.8235, 464580.3643, 464539.3428, 428218.1313, 439979.1507, 458280.2369, 201940.0623 } },
        { 4836, 54, { 6257457.9686, 4206530.0560, 463970.6621, 463869.2070, 427614.0459, 452092.5520, 469436.2340, 194800.0545 } } } },
};

/* THE REFERENCE: the title's drawing as states/title.c had it up to engine
 * 0.43 (its title_draw and draw_hiscore, joined; 'title_shown_tick' was 0
 * here, the title having first opened at tick 0). Kept as it was written:
 * do not bring it up to date with the engine. Its menu is a zeroed Menu
 * with the title's row height, as the title's was. */
static void ti_title_043(App *app, float alpha)
{
    Renderer *r = &app->renderer;
    const float cx = (float)GAME_WIDTH * 0.5f;
    const Color TITLE_COLOR = ui_theme()->heading, SUB_COLOR = ui_theme()->subtitle, HINT_COLOR = ui_theme()->hint;

    backdrop_draw_title(r, &app->art, app->ui_ticks, alpha);
    backdrop_draw(r, &app->art, app->ui_ticks, alpha, 1.0f, NULL);

    float on = (float)(app->ui_ticks - 0) * GAME_TICK_DT;
    float pulse = tune.title_pulse_base + tune.title_pulse_amp * SDL_sinf(app->ui_time * tune.title_pulse_speed);
    float lit = pulse;
    if (on < tune.title_glow_in_time) {
        float k = on / tune.title_glow_in_time;
        k = smoothstepf(k);
        lit = pulse * k;
    }
    const float room = SDL_max((float)GAME_WIDTH - 2.0f * tune.title_logo_margin, 1.0f);
    const float size = font_fit_size(GAME_NAME, tune.title_logo_size, room);
    const float logo_y = tune.title_logo_y + (tune.title_logo_size - size) * 0.5f;
    font_draw_text(r, GAME_NAME, vec2(cx, logo_y), size, FONT_ALIGN_CENTER, color_scale(TITLE_COLOR, lit));
    float w = font_text_width(GAME_NAME, size) * 0.5f;
    neon_line(r, vec2(cx - w, tune.title_logo_line_y), vec2(cx + w, tune.title_logo_line_y), tune.title_logo_line_width, color_scale(TITLE_COLOR, lit / tune.title_logo_line_dim));
    const Texture *dot = art_dot(&app->art);
    float sweep = SDL_fmodf(app->ui_time, tune.title_sweep_period);
    if (dot != NULL && on > tune.title_glow_in_time && sweep < 1.0f) {
        float x = cx - w - tune.title_sweep_margin + (2.0f * w + 2.0f * tune.title_sweep_margin) * sweep;
        renderer_sprite(r, dot, vec2(x, tune.title_sweep_y), tune.title_sweep_width, tune.title_sweep_height, tune.title_sweep_angle, (Color){ 1.0f, 0.9f, 1.0f, 0.22f * SDL_sinf(sweep * SDL_PI_F) });
    }

    font_draw_text(r, GAME_TAGLINE, vec2(cx, tune.title_subtitle_y), tune.title_subtitle_size, FONT_ALIGN_CENTER, SUB_COLOR);

    char ach_text[24];
    snprintf(ach_text, sizeof ach_text, "%d/%d", achievements_unlocked_count(&app->achievements), app->achievements.count);
    const FrontMenu *rows = &app->screens.title.front;
    MenuItemView items[FRONT_MENU_MAX];
    SDL_memset(items, 0, sizeof items);
    for (int i = 0; i < rows->count; i++) {
        const FrontItem *row = &rows->items[i];
        items[i].label = row->words;
        if (row->value[0] != '\0') items[i].value = row->value;
        else if (row->action == FRONT_ACTION_ACHIEVEMENTS) items[i].value = ach_text;
    }
    static Menu menu;   /* zeroed but for what the old title set */
    SDL_memset(&menu, 0, sizeof menu);
    menu.count = app->screens.title.menu.count;
    menu.selected = app->screens.title.menu.selected;
    menu.row_height = tune.title_row_height;
    menu_draw(&menu, r, items, tune.title_menu_y, tune.title_menu_width, app->ui_time);

    if (!app_front_flags().no_scores) {
        const Difficulty d = (Difficulty)app->save.settings.difficulty;
        const GameMode mode = (GameMode)app->save.settings.mode;
        const ScoreTable *t = scores_table(&app->scores, mode, d);
        char hi_text[80];
        snprintf(hi_text, sizeof hi_text, "HI SCORE %s %s  %s %07d", game_mode_name(mode), difficulty_profile(d)->name,
                 t->count > 0 ? t->entries[0].initials : "...", t->count > 0 ? t->entries[0].score : 0);
        font_draw_text(r, hi_text, vec2(cx, tune.title_hiscore_y), tune.title_hiscore_size, FONT_ALIGN_CENTER, SUB_COLOR);
    }

    font_draw_text(r, "ARROWS: CHOOSE   SPACE / ENTER: OK   ESC: BACK", vec2(cx, tune.title_hint_y), tune.title_hint_size,
                   FONT_ALIGN_CENTER, HINT_COLOR);
}

/* A game that names no layout hook: the default table, and exactly the title of 0.43. */
static void ti_default_title(void)
{
    ScreenLayout want;
    TitleNumbers n;
    SDL_memset(&n, 0, sizeof n);
    app_title_numbers(&n);
    title_layout_default(&want, &n);
    CHECK(same_bytes(&st_app.screens.title.layout, &want, sizeof want));
    /* The pointer's rows are where the old title told its menu they were. */
    const Menu *m = &st_app.screens.title.menu;
    CHECK(m->area_set && m->area_top == tune.title_menu_y && m->area_width == tune.title_menu_width);
    CHECK(m->row_height == tune.title_row_height && m->text_size == 0.0f && m->align == MENU_ALIGN_CENTRE);

    const TiGame *recorded = NULL;   /* this game's recorded baseline, if it is one of the two */
    for (int g = 0; g < (int)SDL_arraysize(TI_RECORDED); g++) {
        if (strcmp(TI_RECORDED[g].name, GAME_NAME) == 0) recorded = &TI_RECORDED[g];
    }
    for (int k = 0; k < TI_MOMENT_COUNT; k++) {
        ti_moment(k);
        ti_title_043(&st_app, 0.0f);
        Uint32 old_n = 0;
        const Vertex *old = renderer_collected(&st_app.renderer, &old_n);
        const Uint32 old_runs = renderer_stats(&st_app.renderer).runs;
        SDL_memcpy(st_reference, old, old_n * sizeof old[0]);

        ti_moment(k);
        STATE_DEF_TITLE.draw(&st_app, 0.0f);
        Uint32 now_n = 0;
        const Vertex *now = renderer_collected(&st_app.renderer, &now_n);
        CHECK(old_n > 1000 && now_n == old_n && renderer_stats(&st_app.renderer).runs == old_runs);
        CHECK(now_n == old_n && same_bytes(st_reference, now, old_n * sizeof now[0]));   /* vertex for vertex, bit for bit */
        CHECK(renderer_stats(&st_app.renderer).dropped == 0);
        st_check_recorded("title", k, now, now_n, renderer_stats(&st_app.renderer).runs, recorded != NULL ? &recorded->moments[k] : NULL);
    }
}
#else
/* A game with a layout of its own: still a title that can be used. */
static void ti_own_title(void)
{
    const ScreenLayout *l = &st_app.screens.title.layout;
    const int menu = screen_layout_find(l, SCREEN_PART_MENU, -1);
    REQUIRE(menu >= 0 && l->count <= SCREEN_PARTS_MAX);
    CHECK(st_app.screens.title.menu.area_set);
    for (int i = 0; i < l->count; i++) {
        const ScreenBox box = screen_layout_box(l, i, NULL);
        CHECK(box.x >= 0.0f && box.y >= 0.0f && box.x + box.w <= (float)GAME_WIDTH && box.y + box.h <= (float)GAME_HEIGHT);
    }
    for (int k = 0; k < TI_MOMENT_COUNT; k++) {
        ti_moment(k);
        STATE_DEF_TITLE.draw(&st_app, 0.0f);
        Uint32 n = 0;
        renderer_collected(&st_app.renderer, &n);
        CHECK(n > 1000 && renderer_stats(&st_app.renderer).dropped == 0);
    }
#ifdef GAME_SCREEN_DRAW
    /* Its GAME part, if it added one: the hook draws something in the part's box. */
    const int part = screen_layout_find(l, SCREEN_PART_GAME, -1);
    if (part >= 0) {
        const ScreenBox box = screen_layout_box(l, part, NULL);
        renderer_begin_collect(&st_app.renderer, st_buffer, RENDERER_MAX_VERTICES);
        app_screen_draw_part(&st_app, &st_app.renderer, SCREEN_TITLE, l->parts[part].id, box, 1.5f);
        Uint32 n = 0;
        renderer_collected(&st_app.renderer, &n);
        CHECK(box.w > 0.0f && box.h > 0.0f);
        /* What it draws through the 2D batch lies in the box. A part drawn
         * through a pass of its own (the lit pass: a world behind the menu)
         * pushes nothing here, and that is allowed. */
        if (n > 0) {
            const ScreenBox drawn = st_bounds(0, n);
            CHECK(drawn.x >= box.x - 40.0f && drawn.x + drawn.w <= box.x + box.w + 40.0f);
            CHECK(drawn.y >= box.y - 40.0f && drawn.y + drawn.h <= box.y + box.h + 40.0f);
        }
    }
#endif
}
#endif

static void test_this_game(void)
{
    /* Every screen has a table (the others' are tested in test_screens_menus.c and test_screens_pages.c). */
    for (int id = 0; id < SCREEN_COUNT; id++) {
        ScreenLayout other;
        app_screen_layout((ScreenId)id, &other);
        CHECK(other.count > 0 && other.count <= SCREEN_PARTS_MAX);
    }

    app_today_set_fixed(20261204);   /* the day the tables were recorded (the Daily draws its date) */
    st_app.unattended = true;                                         /* no player file is written */
    st_app.art.textures[ART_DOT] = renderer_test_texture(1, 64, 64);  /* the sweep's picture: a stand-in */
    STATE_DEF_TITLE.enter(&st_app);   /* at tick 0: the logo's glow-up counts from here */
    CHECK(st_app.screens.title.layout.count > 0);
#ifndef GAME_SCREEN_LAYOUT
    ti_default_title();
#else
    ti_own_title();
#endif
#ifndef GAME_KIND_GAME
    /* A world and a campaign (core/project.h) play no attract-mode demo: a title left
     * alone far longer than tune.title_idle_seconds stays the title. */
    CHECK(app_front_flags().no_demo);
    st_app.screens.title.idle = tune.title_idle_seconds * 2.0f;
    STATE_DEF_TITLE.update(&st_app, GAME_TICK_DT);
    CHECK(state_top(&st_app.states) != STATE_DEMO);
#endif
}

/* ---- The tick hook (GAME_SCREEN_TICK) --------------------------------------- */

enum { TI_TICKS = 50 };                  /* the ticks the title is run for: more than one beat */
#define TI_BEAT 0.25f                    /* the test hook's sound: at each quarter second of the menus' clock */
static int      ti_calls;                /* how many times the hook was asked */
static ScreenId ti_screen[TI_TICKS + 4]; /* what it was handed each time */
static float    ti_time[TI_TICKS + 4];
static float    ti_dt[TI_TICKS + 4];
static int      ti_asked;                /* how many sounds it asked for */

/* True when the tick that ran the clock over (time - dt, time] passed a beat. */
static bool ti_tick_due(float time, float dt)
{
    return SDL_floorf(time / TI_BEAT) != SDL_floorf((time - dt) / TI_BEAT);
}

/* A game's GAME_SCREEN_TICK as the engine calls it: records what it is
 * handed, and asks for a sound on the title's beats. */
static void ti_tick_hook(ScreenId screen, float time, float dt, ScreenSounds *sounds)
{
    if (ti_calls < TI_TICKS + 4) {
        ti_screen[ti_calls] = screen;
        ti_time[ti_calls] = time;
        ti_dt[ti_calls] = dt;
    }
    ti_calls++;
    CHECK(sounds->count == 0);   /* handed empty */
    if (screen == SCREEN_TITLE && ti_tick_due(time, dt)) {
        CHECK(screen_sounds_add(sounds, SFX_MENU_SELECT, 0.5f, -0.75f));
        ti_asked++;
    }
}

/* One tick of the App as app_update runs it: the clock, then the screens. */
static void ti_app_tick(void)
{
    st_app.ui_ticks++;
    st_app.ui_time = app_ui_time(st_app.ui_ticks);
    state_update(&st_app, GAME_TICK_DT);
}

/* The voices playing the sound the test hook asks for. */
static int ti_voices(const AudioSound *sound)
{
    int n = 0;
    for (int v = 0; v < MIXER_MAX_VOICES; v++) {
        if (st_app.audio.mix.voices[v].active && st_app.audio.mix.voices[v].samples == sound->samples) n++;
    }
    return n;
}

static void test_screen_sounds_add(void)
{
    ScreenSounds s;
    SDL_memset(&s, 0, sizeof s);
    CHECK(screen_sounds_add(&s, SFX_MENU_MOVE, 2.0f, -3.0f));   /* clamped, not refused */
    CHECK(s.count == 1 && s.sound[0].id == SFX_MENU_MOVE && s.sound[0].volume == 1.0f && s.sound[0].pan == -1.0f);
    CHECK(!screen_sounds_add(&s, SFX_COUNT, 1.0f, 0.0f) && !screen_sounds_add(&s, (SfxId)-1, 1.0f, 0.0f));
    CHECK(s.count == 1);
    for (int i = 1; i < SCREEN_SOUNDS_MAX; i++) CHECK(screen_sounds_add(&s, SFX_MENU_BACK, 0.5f, 0.0f));
    CHECK(!screen_sounds_add(&s, SFX_MENU_BACK, 0.5f, 0.0f) && s.count == SCREEN_SOUNDS_MAX);   /* full */
}

static void test_tick_hook(void)
{
    /* A mixer with no device (offline): audio_play starts voices in it as
     * it would with one, and mixer_mix (called here) plays them. */
    mixer_open_offline(&st_app.audio.mix);   /* closed below */
    static float samples[4800];   /* a tenth of a second of a steady tone: static, so not on the stack */
    for (int i = 0; i < 4800; i++) samples[i] = 0.5f;
    AudioSound *sound = &st_app.audio.sound_sets[AUDIO_SFX_SET_RETRO][SFX_MENU_SELECT];
    sound->samples = samples;   /* BORROWED for the test: set back to NULL below, so nothing frees it */
    sound->count = 4800;
    st_app.audio.music_current = -1;   /* no track (audio_init's start; a zeroed Audio would name track 0) */

    /* Without a hook (halls and the starter name none): nothing is asked, nothing plays. */
    const ScreenTickHook before = app_screen_tick_hook_set(NULL);
    state_reset(&st_app, STATE_TITLE);
    for (int t = 0; t < TI_TICKS; t++) ti_app_tick();
    CHECK(ti_voices(sound) == 0);

    /* With one: asked once a tick on the title, the clock rising a tick at a time. */
    app_screen_tick_hook_set(ti_tick_hook);
    st_app.screens.title.idle = 0.0f;   /* no demo begins */
    for (int t = 0; t < TI_TICKS; t++) ti_app_tick();
    CHECK(ti_calls == TI_TICKS);
    for (int t = 0; t < TI_TICKS && t < ti_calls; t++) {
        CHECK(ti_screen[t] == SCREEN_TITLE && ti_dt[t] == GAME_TICK_DT);
        if (t > 0) CHECK(SDL_fabsf(ti_time[t] - ti_time[t - 1] - GAME_TICK_DT) < 1e-4f);
    }
    CHECK(ti_time[TI_TICKS - 1] == st_app.ui_time);   /* the clock GAME_SCREEN_DRAW is handed */
    /* Its sounds reached the mixer: one voice each (no more than the
     * copies of one sound the mixer starts together), left of centre. */
    CHECK(ti_asked >= 2);
    CHECK(ti_voices(sound) == SDL_min(ti_asked, MIXER_SAME_START));
    for (int v = 0; v < MIXER_MAX_VOICES; v++) {
        const MixerVoice *voice = &st_app.audio.mix.voices[v];
        if (voice->active && voice->samples == sound->samples) CHECK(voice->gain_l > voice->gain_r && voice->gain_r > 0.0f);
    }
    /* ...and are heard at the settings' volume: some at full, none at zero. */
    enum { FRAMES = 64 };
    static float out[FRAMES * AUDIO_CHANNELS];
    audio_take_tuning(&st_app.audio);
    mixer_mix(&st_app.audio.mix, out, FRAMES);
    CHECK(out[0] > out[1] && out[1] > 0.0f);   /* left louder than right */
    audio_set_volumes(&st_app.audio, 0.0f, 0.0f);
    mixer_mix(&st_app.audio.mix, out, FRAMES);
    CHECK(out[0] == 0.0f && out[1] == 0.0f);

    /* A screen opened over the title takes the calls: the title is asked nothing more. */
    state_push(&st_app, STATE_SETTINGS);
    const int calls = ti_calls;
    ti_app_tick();
    CHECK(ti_calls == calls + 1 && ti_screen[calls] == SCREEN_SETTINGS);

    app_screen_tick_hook_set(before);
    mixer_close(&st_app.audio.mix);   /* zeroed again, as the other tests found it */
    sound->samples = NULL;
    sound->count = 0;
    st_app.audio.music_current = 0;   /* the zeroed App as the other tests found it */
}

int main(void)
{
    printf("test_title\n");
    /* The references and recorded drawings below are the neon arcade look
     * (every game's before the holographic HUD): checked in it, whatever
     * the game's own theme (ui/theme.h; test_screen_parts.c checks the
     * holographic look). */
    UiTheme neon;
    ui_theme_neon(&neon);
    ui_theme_set(&neon);
    test_table();
    test_default_table();
    test_layouts();
    test_words();
    test_menu_place();
    test_this_game();
    test_screen_sounds_add();
    test_tick_hook();
    return test_finish();
}
